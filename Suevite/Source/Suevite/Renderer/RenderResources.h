#pragma once

#include "Suevite/Asset/MeshSource.h"
#include "Suevite/Asset/TextureSource.h"
#include "Suevite/Core/Base.h"
#include "Suevite/Core/MemoryTracker.h"

#include <nvrhi/nvrhi.h>

#include <memory>
#include <unordered_map>
#include <vector>

namespace Suevite {

	class GpuMemory;

	struct GpuMesh
	{
		nvrhi::BufferHandle VertexBuffer;
		nvrhi::BufferHandle IndexBuffer;
		// Morph target deltas (see Morphing.glsl); null without morph targets or when the texture could not be created.
		nvrhi::TextureHandle MorphDeltas;
	};

	// GPU copies of CPU assets, created on first use and keyed by the source object. When an asset is
	// reloaded (new source object), the stale GPU copy is released on the next CollectGarbage(). A copy can also be evicted to
	// save memory: its source is still there, so the next use uploads it again.
	class RenderResources
	{
	public:
		// Without `memory` (GraphicsDevice::GetMemory) every resource gets its own driver allocation.
		explicit RenderResources(nvrhi::IDevice* device, GpuMemory* memory = nullptr);
		~RenderResources();

		RenderResources(const RenderResources&) = delete;
		RenderResources& operator=(const RenderResources&) = delete;

		// Uploads happen on the given command list, which must be open.
		const GpuMesh* GetMesh(const Ref<MeshSource>& source, nvrhi::ICommandList* commandList);
		// sRGB textures (albedo, emissive) are sampled with hardware sRGB decoding. Full mip chain.
		nvrhi::ITexture* GetTexture(const Ref<TextureSource>& source, bool srgb, nvrhi::ICommandList* commandList);

		nvrhi::ITexture* GetWhiteTexture() const { return m_White; }
		nvrhi::ITexture* GetBlackTexture() const { return m_Black; }
		nvrhi::ITexture* GetFlatNormalTexture() const { return m_FlatNormal; }
		// A one-texel zero RGBA32F texture bound in place of morph deltas for meshes without them.
		nvrhi::ITexture* GetEmptyMorphTexture() const { return m_EmptyMorph; }

		// Releases GPU copies whose source assets no longer exist.
		void CollectGarbage();

		// Starts the frame that later uses count for.
		void BeginFrame() { m_Frame++; }
		struct Eviction
		{
			uint32_t Resources = 0;
			// The released textures, for caches that hold them alive. Compare the pointers only.
			std::vector<const nvrhi::ITexture*> Textures;
		};
		// Releases copies that no view of this renderer used for IdleFrames, least recently used first, until `bytes` are freed
		// or none is left. The memory returns once the GPU is done with it and nothing else holds the textures.
		Eviction Evict(uint64_t bytes);
		// About a second: long enough that looking around does not upload the same textures over and over.
		static constexpr uint64_t IdleFrames = 60;
		void Clear();

		// Creates the default textures; call once with an open command list before rendering.
		void Initialize(nvrhi::ICommandList* commandList);

	private:
		nvrhi::TextureHandle CreateTexture(const TextureSource& source, bool srgb, const char* debugName, nvrhi::ICommandList* commandList);
		nvrhi::TextureHandle CreateMorphTexture(uint32_t width, uint32_t height, const std::string& debugName);
		nvrhi::TextureHandle Allocate(const nvrhi::TextureDesc& desc);
		nvrhi::BufferHandle Allocate(const nvrhi::BufferDesc& desc);

	private:
		bool m_ReportedBC7Fallback = false; // Warn once per renderer that BC7 textures are decoded to RGBA8.
		nvrhi::IDevice* m_Device = nullptr;
		GpuMemory* m_Memory = nullptr;
		uint64_t m_Frame = 0;

		struct MeshEntry
		{
			std::weak_ptr<MeshSource> Source;
			GpuMesh Mesh;
			MemoryAllocation Memory{ MemoryCategory::GpuBuffers };
			uint64_t Bytes = 0; // On the GPU.
			uint64_t LastUsed = 0;
		};
		struct TextureEntry
		{
			std::weak_ptr<TextureSource> Source;
			nvrhi::TextureHandle Texture;
			bool Failed = false;
			MemoryAllocation Memory{ MemoryCategory::GpuTextures };
			uint64_t Bytes = 0; // On the GPU.
			uint64_t LastUsed = 0;
		};
		std::unordered_map<const MeshSource*, MeshEntry> m_Meshes;
		std::unordered_map<const TextureSource*, TextureEntry> m_Textures[2];

		nvrhi::TextureHandle m_White;
		nvrhi::TextureHandle m_Black;
		nvrhi::TextureHandle m_FlatNormal;
		nvrhi::TextureHandle m_EmptyMorph;
	};

}
