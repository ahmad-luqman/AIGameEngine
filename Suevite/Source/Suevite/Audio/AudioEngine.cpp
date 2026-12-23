#include "Suevite/Audio/AudioEngine.h"

#include "Suevite/Audio/AudioDecoders.h"
#include "Suevite/Audio/Limiter.h"
#include "Suevite/Core/Assert.h"
#include "Suevite/Core/FileSystem.h"
#include "Suevite/Core/Log.h"

#include <miniaudio.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <exception>
#include <filesystem>
#include <memory>
#include <mutex>
#include <span>
#include <string_view>
#include <type_traits>
#include <vector>

namespace Suevite {

	namespace {

		// Frames mixed per step without a device. Stream page refills run between steps.
		constexpr ma_uint64 MixChunkFrames = 1024;
		// Bounds the job loop of one step: miniaudio re-posts a job that ran out of order and reports success, so
		// a job whose predecessor was lost could otherwise spin forever. Far above the jobs one step creates.
		constexpr int MaxJobsPerChunk = 256;

		// Longer requests are refused: they would only come from a broken caller, and the frame count must fit.
		constexpr float MaxMixSeconds = 3600.0f;

		// Uninitializes and frees a log.
		struct LogDeleter
		{
			void operator()(ma_log* log) const
			{
				ma_log_uninit(log);
				delete log;
			}
		};
		using LogHandle = std::unique_ptr<ma_log, LogDeleter>;

		std::mutex s_Mutex;
		// miniaudio's diagnostics (decoder and device messages), forwarded to the engine log. Declared first so
		// it outlives the engine and the resource manager, which both write to it.
		LogHandle s_Log;
		std::unique_ptr<ma_engine> s_Engine;
		// Null without an output device. It calls the engine, which stops it before anything it uses goes.
		std::unique_ptr<ma_device> s_Device;
		// Applied to every mix, with or without a device.
		std::unique_ptr<Limiter> s_Limiter;
		// The engine's own rather than miniaudio's internal one, which could not be given the Ogg decoders.
		std::unique_ptr<ma_resource_manager> s_ResourceManager;
		// Report a persistent problem once until it clears, instead of every mix step.
		std::atomic<bool> s_JobBoundReported = false;
		std::atomic<bool> s_MixFailureReported = false;

		// A stored clip at least this long is read as it decodes, which skips its hash check; a shorter one costs little
		// memory, and is read whole so that damage still fails its load.
		constexpr uint64_t MinStreamedArchiveBytes = uint64_t{ 1024 } * 1024;

		// The resource managers open clips through this VFS. A long file a mounted archive (FileSystem::Mount, an exported
		// game's Assets.bpak) stores uncompressed is read from the archive as it decodes; any other is read whole and served
		// from memory (a zstd frame cannot be read in part, and a short clip keeps its hash check). Anything else goes to
		// miniaudio's default VFS.
		struct ArchiveVfs
		{
			// First: miniaudio reads the callbacks through the ma_vfs pointer.
			ma_vfs_callbacks Callbacks;
			ma_default_vfs Disk;
		};

		// miniaudio casts the ma_vfs pointer to its callbacks, and GetDisk casts it back.
		static_assert(std::is_standard_layout_v<ArchiveVfs> && offsetof(ArchiveVfs, Callbacks) == 0);

		struct VfsFile
		{
			// An archive entry read whole.
			std::vector<uint8_t> Data;
			// Set for an archive entry read as it decodes. Holds the archive open.
			FileSystem::MountedFile Stored;
			uint64_t Cursor = 0;
			// Set for a file on disk, which the default VFS serves instead.
			ma_vfs_file Disk = nullptr;

			uint64_t GetSize() const { return Stored ? Stored.GetEntry().Size : Data.size(); }
		};

		ma_vfs* GetDisk(ma_vfs* vfs)
		{
			return &reinterpret_cast<ArchiveVfs*>(vfs)->Disk;
		}

		// Narrow paths are UTF-8: AudioSystem passes path.c_str() only off Windows, where native narrow text is UTF-8, and
		// uses the wide entry point on Windows. Wide paths are native.
		std::filesystem::path VfsPath(const char* pathText)
		{
			return FileSystem::PathFromUtf8(pathText);
		}

		std::filesystem::path VfsPath(const wchar_t* pathText)
		{
			return std::filesystem::path(pathText);
		}

		// Called from miniaudio (C, possibly on its job thread): no exception may leave it. pathText converts to the path the
		// archive is asked about.
		ma_result OpenVfsFile(ma_vfs* vfs, const auto* pathText, ma_uint32 openMode, ma_vfs_file* outFile, const auto& openDisk)
		{
			try
			{
				auto file = std::make_unique<VfsFile>();
				const FileSystem::MountedFile mounted = (openMode & MA_OPEN_MODE_WRITE) == 0 ? FileSystem::FindMounted(VfsPath(pathText)) : FileSystem::MountedFile{};
				if (mounted && mounted.GetEntry().Compression == PackArchive::Method::Store && mounted.GetEntry().Size >= MinStreamedArchiveBytes)
					file->Stored = mounted;
				else if (mounted)
				{
					// No reason can travel through miniaudio's result code: the log gets it (ReadMounted without outError).
					auto data = FileSystem::ReadMounted(mounted);
					if (!data)
						return MA_IO_ERROR;
					file->Data = std::move(*data);
				}
				else if (const ma_result result = openDisk(GetDisk(vfs), &file->Disk); result != MA_SUCCESS)
					return result;
				*outFile = file.release();
				return MA_SUCCESS;
			}
			catch (const std::bad_alloc&)
			{
				return MA_OUT_OF_MEMORY;
			}
			catch (const std::exception& exception)
			{
				// Formatting can still run out of memory; the conversions themselves never throw.
				try
				{
					SV_CORE_ERROR("AudioEngine: cannot open '{}': {}", FileSystem::PathToUtf8(VfsPath(pathText)), exception.what());
				}
				catch (...)
				{
					SV_CORE_ERROR("AudioEngine: cannot open an audio file: {}", exception.what());
				}
				return MA_IO_ERROR;
			}
			catch (...)
			{
				return MA_IO_ERROR;
			}
		}

		// A narrow path on Windows would reach the disk through CreateFileA (the ANSI code page): opened wide instead, so it
		// names the same file the archive lookup did.
		ma_result VfsOpen(ma_vfs* vfs, const char* path, ma_uint32 openMode, ma_vfs_file* outFile)
		{
			return OpenVfsFile(vfs, path, openMode, outFile, [&](ma_vfs* disk, ma_vfs_file* diskFile) {
#if defined(SV_PLATFORM_WINDOWS)
				return ma_vfs_open_w(disk, VfsPath(path).c_str(), openMode, diskFile);
#else
				return ma_vfs_open(disk, path, openMode, diskFile);
#endif
			});
		}

		ma_result VfsOpenW(ma_vfs* vfs, const wchar_t* path, ma_uint32 openMode, ma_vfs_file* outFile)
		{
			return OpenVfsFile(vfs, path, openMode, outFile, [&](ma_vfs* disk, ma_vfs_file* diskFile) { return ma_vfs_open_w(disk, path, openMode, diskFile); });
		}

		ma_result VfsClose(ma_vfs* vfs, ma_vfs_file handle)
		{
			std::unique_ptr<VfsFile> file(static_cast<VfsFile*>(handle));
			return file->Disk ? ma_vfs_close(GetDisk(vfs), file->Disk) : MA_SUCCESS;
		}

		ma_result VfsRead(ma_vfs* vfs, ma_vfs_file handle, void* destination, size_t size, size_t* outRead)
		{
			auto* file = static_cast<VfsFile*>(handle);
			if (file->Disk)
				return ma_vfs_read(GetDisk(vfs), file->Disk, destination, size, outRead);
			auto count = static_cast<size_t>(std::min<uint64_t>(size, file->GetSize() - file->Cursor));
			if (file->Stored)
			{
				// No exception may reach miniaudio (C), and the error text allocates.
				try
				{
					std::string error;
					const auto copied = file->Stored.GetArchive()->ReadStored(file->Stored.GetEntry(), file->Cursor, destination, count, error);
					if (!copied)
					{
						SV_CORE_ERROR("AudioEngine: {}", error);
						return MA_IO_ERROR;
					}
					count = *copied;
				}
				catch (...)
				{
					return MA_IO_ERROR;
				}
			}
			else if (count > 0)
				std::memcpy(destination, file->Data.data() + file->Cursor, count);
			file->Cursor += count;
			if (outRead)
				*outRead = count;
			// As the default VFS reports it: a short read succeeds, an empty one at the end is MA_AT_END.
			return count == 0 && size > 0 ? MA_AT_END : MA_SUCCESS;
		}

		ma_result VfsWrite(ma_vfs* vfs, ma_vfs_file handle, const void* source, size_t size, size_t* outWritten)
		{
			auto* file = static_cast<VfsFile*>(handle);
			return file->Disk ? ma_vfs_write(GetDisk(vfs), file->Disk, source, size, outWritten) : MA_ACCESS_DENIED;
		}

		ma_result VfsSeek(ma_vfs* vfs, ma_vfs_file handle, ma_int64 offset, ma_seek_origin origin)
		{
			auto* file = static_cast<VfsFile*>(handle);
			if (file->Disk)
				return ma_vfs_seek(GetDisk(vfs), file->Disk, offset, origin);
			const auto size = static_cast<ma_int64>(file->GetSize());
			ma_int64 base = size;
			if (origin == ma_seek_origin_start)
				base = 0;
			else if (origin == ma_seek_origin_current)
				base = static_cast<ma_int64>(file->Cursor);
			// Both within [0, size]: no overflow.
			if (offset < -base || offset > size - base)
				return MA_BAD_SEEK;
			file->Cursor = static_cast<uint64_t>(base + offset);
			return MA_SUCCESS;
		}

		ma_result VfsTell(ma_vfs* vfs, ma_vfs_file handle, ma_int64* outCursor)
		{
			auto* file = static_cast<VfsFile*>(handle);
			if (file->Disk)
				return ma_vfs_tell(GetDisk(vfs), file->Disk, outCursor);
			*outCursor = static_cast<ma_int64>(file->Cursor);
			return MA_SUCCESS;
		}

		ma_result VfsInfo(ma_vfs* vfs, ma_vfs_file handle, ma_file_info* outInfo)
		{
			auto* file = static_cast<VfsFile*>(handle);
			if (file->Disk)
				return ma_vfs_info(GetDisk(vfs), file->Disk, outInfo);
			outInfo->sizeInBytes = file->GetSize();
			return MA_SUCCESS;
		}

		// Created on first use and never destroyed: every engine's resource manager keeps a pointer to it.
		ma_vfs* GetArchiveVfs()
		{
			static ArchiveVfs* s_Vfs = [] {
				auto* vfs = new ArchiveVfs{};
				vfs->Callbacks = { &VfsOpen, &VfsOpenW, &VfsClose, &VfsRead, &VfsWrite, &VfsSeek, &VfsTell, &VfsInfo };
				ma_default_vfs_init(&vfs->Disk, nullptr);
				return vfs;
			}();
			return s_Vfs;
		}

		void ForwardMiniaudioLog(void* /*userData*/, ma_uint32 level, const char* message)
		{
			// Forwarded as warnings, miniaudio's errors included: it reports probing failures (a missing output
			// device, an unsupported backend) that the engine recovers from, and the failures that matter (a clip
			// that does not load) are logged as errors by the engine itself, with context. May run on the audio
			// thread; the engine log is thread-safe.
			if (level > MA_LOG_LEVEL_WARNING)
				return;
			std::string_view text = message ? message : "";
			text = text.substr(0, text.find_last_not_of("\r\n") + 1);
			SV_CORE_WARN("miniaudio: {}", text);
		}

		// Null (logged) when miniaudio cannot create a log; its diagnostics are then dropped.
		LogHandle CreateForwardingLog()
		{
			auto log = std::make_unique<ma_log>();
			if (const ma_result result = ma_log_init(nullptr, log.get()); result != MA_SUCCESS)
			{
				SV_CORE_WARN("AudioEngine: cannot create miniaudio's log ({}); its messages are dropped", ma_result_description(result));
				return nullptr;
			}
			LogHandle handle(log.release());
			if (const ma_result result = ma_log_register_callback(handle.get(), ma_log_callback_init(&ForwardMiniaudioLog, nullptr)); result != MA_SUCCESS)
				SV_CORE_WARN("AudioEngine: cannot forward miniaudio's log ({}); its messages are dropped", ma_result_description(result));
			return handle;
		}

		// Runs the pending jobs of a device-less engine's resource manager. It has no job thread, so nothing else runs them: a
		// stream posts a job to refill each page it finishes and would fall silent after its first two pages.
		void RunResourceJobs(ma_resource_manager* resourceManager)
		{
			for (int i = 0; i < MaxJobsPerChunk; i++)
			{
				const ma_result result = ma_resource_manager_process_next_job(resourceManager);
				if (result == MA_NO_DATA_AVAILABLE || result == MA_CANCELLED)
				{
					s_JobBoundReported = false;
					return;
				}
				// Only a stream already in an error state fails a job, and that affects only its sound: keep going.
				// (miniaudio treats a decode error inside a page as the end of the clip, so a file that is corrupt
				// part-way just ends early; its load errors come through the forwarded log.)
				if (result != MA_SUCCESS)
					SV_CORE_ERROR("AudioEngine: a resource-manager job failed: {}", ma_result_description(result));
			}
			if (!s_JobBoundReported.exchange(true))
				SV_CORE_ERROR("AudioEngine: more than {} resource-manager jobs in one mix step; a stream's job is stuck re-posting itself", MaxJobsPerChunk);
		}

		// Mixes the next frames and limits them. All of them, unlike miniaudio's own hook behind the mix, which is given only
		// the frames some input produced: the last ones would wait in the limiter until something plays again.
		ma_result MixFrames(ma_engine* engine, float* output, ma_uint64 frameCount)
		{
			// Silence where nothing plays. MA_AT_END is no failure: miniaudio's graph passes it up from an input it read last,
			// and the frames are still a complete mix.
			const ma_result result = ma_engine_read_pcm_frames(engine, output, frameCount, nullptr);
			if (result != MA_SUCCESS && result != MA_AT_END)
				return result;
			auto* limiter = static_cast<Limiter*>(engine->pProcessUserData);
			limiter->Process({ output, static_cast<size_t>(frameCount) * limiter->GetChannels() });
			return MA_SUCCESS;
		}

		// Mixes the given duration when there is no device, appending the frames to output when it is not null.
		// False (output unchanged) when a device is present (it pulls the mix itself), the engine is not
		// initialized, seconds is not a finite number up to MaxMixSeconds, or the mix fails.
		bool MixDeviceless(float seconds, std::vector<float>* output)
		{
			ma_engine* engine = nullptr;
			ma_resource_manager* resourceManager = nullptr;
			{
				std::scoped_lock lock(s_Mutex);
				if (s_Device || !s_Engine)
					return false;
				engine = s_Engine.get();
				resourceManager = s_ResourceManager.get();
			}
			if (!std::isfinite(seconds) || seconds > MaxMixSeconds)
			{
				SV_CORE_ERROR("AudioEngine: cannot mix a duration of {} seconds (at most {})", seconds, MaxMixSeconds);
				return false;
			}
			if (seconds <= 0.0f)
				return true;

			const size_t outputSize = output ? output->size() : 0;
			const ma_uint32 channels = ma_engine_get_channels(engine);
			ma_uint64 remaining = static_cast<ma_uint64>(seconds * static_cast<float>(ma_engine_get_sample_rate(engine)));
			std::vector<float> scratch(static_cast<size_t>(channels) * MixChunkFrames);
			while (remaining > 0)
			{
				// Before every step, so the stream pages stay ahead of the read: a stream plays exactly the
				// samples of the decoded clip.
				RunResourceJobs(resourceManager);
				const ma_uint64 frames = std::min(remaining, MixChunkFrames);
				if (const ma_result result = MixFrames(engine, scratch.data(), frames); result != MA_SUCCESS)
				{
					if (!s_MixFailureReported.exchange(true))
						SV_CORE_ERROR("AudioEngine: mixing without a device failed: {}", ma_result_description(result));
					if (output)
						output->resize(outputSize);
					return false;
				}
				if (output)
					output->insert(output->end(), scratch.begin(), scratch.begin() + static_cast<std::ptrdiff_t>(frames * channels));
				remaining -= frames;
			}
			s_MixFailureReported = false;
			return true;
		}

		// The device's audio thread asks for the next frames.
		void MixForDevice(ma_device* device, void* output, const void*, ma_uint32 frameCount)
		{
			MixFrames(static_cast<ma_engine*>(device->pUserData), static_cast<float*>(output), frameCount);
		}

		// The default output device in its own format, set up as an engine sets up a device of its own, and not started (the
		// engine does that): the resource manager needs its sample rate, and the engine both. Null, with the reason, when there
		// is none.
		std::unique_ptr<ma_device> CreateDevice(ma_log* log, ma_engine* engine, ma_result& outResult)
		{
			ma_context_config contextConfig = ma_context_config_init();
			contextConfig.pLog = log;
			ma_device_config config = ma_device_config_init(ma_device_type_playback);
			config.playback.format = ma_format_f32;
			config.dataCallback = &MixForDevice;
			config.pUserData = engine;
			// The engine writes every frame, and clips them.
			config.noPreSilencedOutputBuffer = MA_TRUE;
			config.noClip = MA_TRUE;
			auto device = std::make_unique<ma_device>();
			outResult = ma_device_init_ex(nullptr, 0, &contextConfig, &config, device.get());
			return outResult == MA_SUCCESS ? std::move(device) : nullptr;
		}

		// Loads and decodes clips, in the format of miniaudio's internal manager. With a device a job thread does it. Without
		// one the mix runs on the caller's thread and so do the jobs: loads and frees inside ma_sound_init/uninit, and stream
		// page refills in MixDeviceless. Null, with the reason, on failure.
		std::unique_ptr<ma_resource_manager> CreateResourceManager(ma_log* log, ma_uint32 sampleRate, bool threaded, ma_result& outResult)
		{
			ma_resource_manager_config config = ma_resource_manager_config_init();
			config.pLog = log;
			config.pVFS = GetArchiveVfs();
			config.decodedFormat = ma_format_f32;
			config.decodedChannels = 0;
			config.decodedSampleRate = sampleRate;
			const std::span<ma_decoding_backend_vtable*> backends = GetDecoderBackends();
			config.ppCustomDecodingBackendVTables = backends.data();
			config.customDecodingBackendCount = static_cast<ma_uint32>(backends.size());
			if (!threaded)
			{
				config.jobThreadCount = 0;
				config.flags |= MA_RESOURCE_MANAGER_FLAG_NO_THREADING;
			}
			auto resourceManager = std::make_unique<ma_resource_manager>();
			outResult = ma_resource_manager_init(&config, resourceManager.get());
			return outResult == MA_SUCCESS ? std::move(resourceManager) : nullptr;
		}

		// Starts the device; format applies without one. outLimiter has to outlive the engine.
		ma_result InitEngine(ma_engine* engine, ma_log* log, ma_device* device, ma_resource_manager* resourceManager, const AudioDevicelessFormat& format, std::unique_ptr<Limiter>& outLimiter)
		{
			ma_engine_config config = ma_engine_config_init();
			config.pLog = log;
			config.pResourceManager = resourceManager;
			if (device)
			{
				config.pDevice = device;
			}
			else
			{
				config.noDevice = MA_TRUE;
				config.channels = format.Channels;
				config.sampleRate = format.SampleRate;
			}
			outLimiter = device ? std::make_unique<Limiter>(device->playback.channels, device->sampleRate) : std::make_unique<Limiter>(format.Channels, format.SampleRate);
			// Only carried by the engine, for MixFrames: there is no onProcess.
			config.pProcessUserData = outLimiter.get();
			return ma_engine_init(&config, engine);
		}

	}

	bool AudioEngine::Init(bool headless, const AudioDevicelessFormat& format)
	{
		std::scoped_lock lock(s_Mutex);
		const bool supported = format.Channels >= MinDevicelessChannels && format.Channels <= MaxDevicelessChannels && format.SampleRate >= MinDevicelessSampleRate && format.SampleRate <= MaxDevicelessSampleRate;
		if (!supported)
		{
			SV_CORE_ERROR("AudioEngine: unsupported device-less format ({} channels at {} Hz)", format.Channels, format.SampleRate);
			return false;
		}
		if (s_Engine)
		{
			// Already running: a device-less engine in another format would hand the caller output it does not expect.
			if (!s_Device && (ma_engine_get_channels(s_Engine.get()) != format.Channels || ma_engine_get_sample_rate(s_Engine.get()) != format.SampleRate))
			{
				SV_CORE_ERROR("AudioEngine: already running without a device at {} channels and {} Hz, not {} and {}", ma_engine_get_channels(s_Engine.get()), ma_engine_get_sample_rate(s_Engine.get()), format.Channels, format.SampleRate);
				return false;
			}
			return true;
		}

		LogHandle log = CreateForwardingLog();
		auto engine = std::make_unique<ma_engine>();
		std::unique_ptr<ma_device> device;
		if (!headless)
		{
			ma_result result = MA_SUCCESS;
			device = CreateDevice(log.get(), engine.get(), result);
			if (!device)
				SV_CORE_WARN("AudioEngine: no audio output device available ({}); audio will be silent", ma_result_description(result));
		}

		ma_result result = MA_SUCCESS;
		std::unique_ptr<Limiter> limiter;
		auto resourceManager = CreateResourceManager(log.get(), device ? device->sampleRate : format.SampleRate, device != nullptr, result);
		if (resourceManager)
			result = InitEngine(engine.get(), log.get(), device.get(), resourceManager.get(), format, limiter);
		// A device can open and still not start.
		if (result != MA_SUCCESS && device)
		{
			SV_CORE_WARN("AudioEngine: cannot play through the audio output device ({}); audio will be silent", ma_result_description(result));
			if (resourceManager)
				ma_resource_manager_uninit(resourceManager.get());
			ma_device_uninit(device.get());
			device.reset();
			resourceManager = CreateResourceManager(log.get(), format.SampleRate, false, result);
			if (resourceManager)
				result = InitEngine(engine.get(), log.get(), nullptr, resourceManager.get(), format, limiter);
		}
		if (result != MA_SUCCESS)
		{
			SV_CORE_ERROR("AudioEngine: failed to initialize the audio {}: {}", resourceManager ? "engine" : "resource manager", ma_result_description(result));
			if (resourceManager)
				ma_resource_manager_uninit(resourceManager.get());
			return false;
		}
		s_Log = std::move(log);
		s_Engine = std::move(engine);
		s_Device = std::move(device);
		s_Limiter = std::move(limiter);
		s_ResourceManager = std::move(resourceManager);
		if (s_Device)
			SV_CORE_INFO("AudioEngine: output device initialized");
		return true;
	}

	void AudioEngine::Shutdown()
	{
		std::scoped_lock lock(s_Mutex);
		if (!s_Engine)
			return;
		// Stops the device, so nothing calls the engine any more.
		ma_engine_uninit(s_Engine.get());
		if (s_Device)
			ma_device_uninit(s_Device.get());
		s_Device.reset();
		s_Engine.reset();
		s_Limiter.reset();
		// After the engine, which was built on it (an engine never uninitializes a manager it was given). Every
		// AudioSystem must already be destroyed: each sound holds a data source from this manager.
		ma_resource_manager_uninit(s_ResourceManager.get());
		s_ResourceManager.reset();
		s_Log.reset();
	}

	bool AudioEngine::IsInitialized()
	{
		std::scoped_lock lock(s_Mutex);
		return s_Engine != nullptr;
	}

	bool AudioEngine::HasDevice()
	{
		std::scoped_lock lock(s_Mutex);
		return s_Device != nullptr;
	}

	ma_engine* AudioEngine::GetEngine()
	{
		std::scoped_lock lock(s_Mutex);
		return s_Engine.get();
	}

	float AudioEngine::GetLimiterGain()
	{
		std::scoped_lock lock(s_Mutex);
		return s_Limiter ? s_Limiter->GetGain() : 1.0f;
	}

	void AudioEngine::ResetDevicelessLimiter()
	{
		std::scoped_lock lock(s_Mutex);
		if (s_Limiter && !s_Device)
			s_Limiter->Reset();
	}

	void AudioEngine::SetListener(const glm::vec3& position, const glm::vec3& forward, const glm::vec3& up, const glm::vec3& velocity)
	{
		ma_engine* engine = GetEngine();
		if (!engine)
			return;
		ma_engine_listener_set_position(engine, 0, position.x, position.y, position.z);
		ma_engine_listener_set_direction(engine, 0, forward.x, forward.y, forward.z);
		ma_engine_listener_set_world_up(engine, 0, up.x, up.y, up.z);
		ma_engine_listener_set_velocity(engine, 0, velocity.x, velocity.y, velocity.z);
	}

	void AudioEngine::AdvanceDeviceless(float seconds)
	{
		MixDeviceless(seconds, nullptr);
	}

	bool AudioEngine::CanDecode(std::span<const uint8_t> file, std::string& outError)
	{
		if (file.empty())
		{
			outError = "the file is empty";
			return false;
		}
		constexpr ma_uint32 Channels = 2;
		constexpr ma_uint64 ProbeFrames = 64;
		ma_decoder decoder;
		// With the decoders of the resource manager.
		const ma_decoder_config config = MakeDecoderConfig(Channels, 48000);
		ma_result result = ma_decoder_init_memory(file.data(), file.size(), &config, &decoder);
		if (result == MA_SUCCESS)
		{
			// A format's header can pass with no audio behind it.
			float frames[Channels * ProbeFrames];
			ma_uint64 read = 0;
			result = ma_decoder_read_pcm_frames(&decoder, frames, ProbeFrames, &read);
			ma_decoder_uninit(&decoder);
			if (read > 0)
				return true;
		}
		outError = result == MA_AT_END ? "it holds no audio" : ma_result_description(result);
		return false;
	}

	bool AudioEngine::ReadDeviceless(float seconds, std::vector<float>& output)
	{
		return MixDeviceless(seconds, &output);
	}

}
