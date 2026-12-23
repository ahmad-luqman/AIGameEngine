#include "Suevite/ImGui/GameUIOverlay.h"

#include "Suevite/Renderer/SceneRenderer.h"
#include "Suevite/UI/UIRenderer.h"

#include <imgui.h>

#include <optional>
#include <string>

namespace Suevite {

	void DrawGameUIOverlay(ImGuiRenderer& imgui, nvrhi::IDevice* device, Scene& scene, SceneRenderer& renderer, uint32_t width, uint32_t height, bool includeImmediate)
	{
		const glm::vec2 size(static_cast<float>(width), static_cast<float>(height));
		UIFrame frame;
		frame.Build(&scene, size, includeImmediate);
		if (frame.GetCommands().empty())
			return;
		nvrhi::CommandListHandle commandList = device->createCommandList();
		commandList->open();
		frame.Prepare([&](const std::string& texture) { return renderer.GetUITexture(texture, commandList); });
		commandList->close();
		device->executeCommandList(commandList);

		ImDrawList drawList(ImGui::GetDrawListSharedData());
		drawList._ResetForNewFrame();
		drawList.PushTexture(ImGui::GetIO().Fonts->TexRef);
		drawList.PushClipRect(ImVec2(0.0f, 0.0f), ImVec2(size.x, size.y));
		frame.Draw(&drawList, { 0.0f, 0.0f }, size);
		drawList.PopClipRect();
		drawList.PopTexture();
		imgui.RenderDrawList(drawList, size, renderer.GetOverlayFramebuffer());
	}

}
