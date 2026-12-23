#pragma once

#include "Suevite/Core/MemoryTracker.h"
#include "Suevite/Renderer/GpuProfiler.h"

#include <glm/glm.hpp>
#include <nvrhi/nvrhi.h>

#include <unordered_map>

struct ImDrawData;
struct ImDrawList;
struct ImTextureData;

namespace Suevite {

	// Dear ImGui renderer backend on top of nvrhi. Supports ImGuiBackendFlags_RendererHasTextures
	// (dynamic font atlas) and ImGuiBackendFlags_RendererHasVtxOffset.
	//
	// ImTextureID values are nvrhi::ITexture pointers. User textures shown through ImGui::Image must be
	// shader-resource textures that stay alive until the frame that references them has been rendered.
	class ImGuiRenderer
	{
	public:
		bool Init(nvrhi::IDevice* device, bool gpuTimers);
		void Shutdown();

		// Captures pass profile=false to preserve markers without changing the live timing average.
		void Render(ImDrawData* drawData, nvrhi::IFramebuffer* framebuffer, bool profile);
		// Renders one draw list (built outside the ImGui frame, e.g. game UI for a screenshot) into `target`,
		// whose top-left `displaySize` pixels it covers. Uploads pending font atlas updates first.
		void RenderDrawList(ImDrawList& drawList, const glm::vec2& displaySize, nvrhi::IFramebuffer* target);
		const GpuProfiler* GetProfiler() const { return m_Profiler.get(); }

	private:
		void UpdateTexture(ImTextureData* texture, nvrhi::ICommandList* commandList);
		bool EnsureBuffers(const ImDrawData* drawData);
		bool EnsurePipeline(nvrhi::IFramebuffer* framebuffer);
		nvrhi::IBindingSet* GetBindingSet(nvrhi::ITexture* texture);

	private:
		Scope<GpuProfiler> m_Profiler;
		nvrhi::IDevice* m_Device = nullptr;
		nvrhi::CommandListHandle m_CommandList;

		nvrhi::ShaderHandle m_VertexShader;
		nvrhi::ShaderHandle m_PixelShader;
		nvrhi::InputLayoutHandle m_InputLayout;
		nvrhi::BindingLayoutHandle m_BindingLayout;
		nvrhi::SamplerHandle m_Sampler;
		nvrhi::GraphicsPipelineHandle m_Pipeline;
		nvrhi::FramebufferInfo m_PipelineFramebufferInfo;

		nvrhi::BufferHandle m_VertexBuffer;
		nvrhi::BufferHandle m_IndexBuffer;

		struct CachedBindingSet
		{
			nvrhi::BindingSetHandle BindingSet;
			uint64_t LastUsedFrame = 0;
		};
		std::unordered_map<nvrhi::ITexture*, CachedBindingSet> m_BindingSets;
		uint64_t m_FrameIndex = 0;
		MemoryAllocation m_VertexMemory{ MemoryCategory::GpuBuffers };
		MemoryAllocation m_IndexMemory{ MemoryCategory::GpuBuffers };
	};

}
