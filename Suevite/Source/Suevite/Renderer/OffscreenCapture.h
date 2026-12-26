#pragma once

#include "Suevite/Core/Base.h"

#include <nlohmann/json_fwd.hpp>

#include <cstdint>
#include <filesystem>
#include <string>

namespace Suevite {

	class Scene;
	enum class RendererDebugView;

	struct OffscreenCaptureSpecification
	{
		std::string ApplicationName = "Suevite";
		// Which GPU to use, as GraphicsDeviceSpecification::DeviceSelector; empty picks automatically.
		std::string DeviceSelector;
#ifdef SV_DIST
		bool EnableValidation = false;
#else
		bool EnableValidation = true;
#endif
	};

	// Renders scenes to image files for a host without a window (the CLI). The GPU is first touched by the first capture, so
	// a host that never renders needs none. Not for use inside an Application, which owns the process's Vulkan loader.
	class OffscreenCapture
	{
	public:
		explicit OffscreenCapture(OffscreenCaptureSpecification specification);
		~OffscreenCapture();
		OffscreenCapture(const OffscreenCapture&) = delete;
		OffscreenCapture& operator=(const OffscreenCapture&) = delete;

		// Renders the scene from its primary camera to a PNG, with its game UI unless a debug view shows; `includeImmediateUI`
		// adds the scripts' UI.* commands. Fails with a reason when there is no usable GPU or no primary camera.
		bool Capture(Scene& scene, const std::filesystem::path& path, uint32_t width, uint32_t height, RendererDebugView debugView, bool includeImmediateUI, std::string& outError);
		// What render.stats reports, about the last capture; fails before the first. Adds validationErrors: the GPU validation
		// errors so far, or null without the validation layer.
		bool GetStats(nlohmann::json& outStats, std::string& outError) const;
		// The device's mesh and texture memory (GpuMemoryStatistics); null before the first capture.
		nlohmann::json GetMemoryStats() const;

	private:
		struct Impl;

		bool EnsureInitialized(std::string& outError);

	private:
		OffscreenCaptureSpecification m_Specification;
		Scope<Impl> m_Impl;
	};

}
