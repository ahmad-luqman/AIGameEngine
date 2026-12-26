#pragma once

#include "Suevite/Renderer/DynamicResolution.h"

#include <nlohmann/json_fwd.hpp>

#include <cstdint>
#include <iterator>
#include <optional>
#include <string>

namespace Suevite {
	enum class GraphicsQuality
	{
		Off,
		Low,
		High
	};
	inline constexpr const char* GraphicsQualityNames[] = { "Off", "Low", "High" };
	inline constexpr size_t GraphicsQualityCount = 3;
	static_assert(std::size(GraphicsQualityNames) == GraphicsQualityCount);
	inline constexpr uint32_t MaxGpuMemoryBudget = 1024 * 1024; // A TiB.
	const char* GraphicsQualityName(GraphicsQuality quality);
	// Shared shape for project defaults and transient Play preferences. Scripts only change the latter.
	struct GraphicsSettings
	{
		bool VSync = true;
		float RenderScale = 1.0f;
		GraphicsQuality ShadowQuality = GraphicsQuality::High;
		GraphicsQuality SSAOQuality = GraphicsQuality::High;
		DynamicResolutionSettings DynamicResolution;
		// Leaves out what opaque meshes hide from the camera (SceneMeshes::TestOcclusion).
		bool OcclusionCulling = true;
		// MiB of GPU memory for meshes and textures (GpuMemory::SetLimit); 0 follows the driver's budget.
		uint32_t GpuMemoryBudget = 0;
	};
	// Explicit host overrides stay above script preferences, keeping diagnostic CLI runs reproducible.
	struct GraphicsOverrides
	{
		std::optional<bool> VSync;
		std::optional<float> RenderScale;
		std::optional<bool> DynamicResolution;
		std::optional<float> TargetFrameRate;
		std::optional<float> MinRenderScale;
		GraphicsSettings Apply(GraphicsSettings settings) const;
	};
	nlohmann::json SerializeGraphicsSettings(const GraphicsSettings& settings);
	// Strict, atomic partial update. The same spelling is used by project defaults and Lua.
	// All Play sessions accept the diagnostic frame-rate ceiling; project defaults use MaxTargetFrameRate.
	bool PatchGraphicsSettings(const nlohmann::json& patch, GraphicsSettings& settings, std::string& error, float maxTargetFrameRate = MaxTargetFrameRate);
}
