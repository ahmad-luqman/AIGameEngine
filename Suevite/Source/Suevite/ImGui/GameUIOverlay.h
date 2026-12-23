#pragma once

#include "Suevite/ImGui/ImGuiRenderer.h"

#include <cstdint>

namespace Suevite {

	class Scene;
	class SceneRenderer;

	// Draws the scene's game UI over the renderer's last output, as a player sees it at that size: UI components, and with
	// `includeImmediate` the scripts' UI.* commands. Needs a current ImGui context whose renderer backend is `imgui`.
	void DrawGameUIOverlay(ImGuiRenderer& imgui, nvrhi::IDevice* device, Scene& scene, SceneRenderer& renderer, uint32_t width, uint32_t height, bool includeImmediate);

}
