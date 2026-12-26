#pragma once

#include <nvrhi/nvrhi.h>

#include <string>
#include <utility>

namespace Suevite::Tests {
	using namespace nvrhi;

	// Forwards the pinned nvrhi device API while rejecting one named texture or buffer allocation, or every heap, in tests.
	// Real commands and resources still pass through the underlying validation device.
	class FailingDevice final : public RefCounter<IDevice>
	{
	public:
		explicit FailingDevice(IDevice* device)
			: m_Device(device)
		{}
		void FailTexture(std::string name) { m_FailedTexture = std::move(name); }
		void FailBuffer(std::string name) { m_FailedBuffer = std::move(name); }
		void FailHeaps(bool fail) { m_FailHeaps = fail; }
		uint32_t GetFailureCount() const { return m_FailureCount; }
		Object getNativeObject(ObjectType objectType) override { return m_Device->getNativeObject(objectType); }
		bool queryMemoryRequirements(MemoryRequirements& requirements) override { return m_Device->queryMemoryRequirements(requirements); }
		HeapHandle createHeap(const HeapDesc& d) override
		{
			if (m_FailHeaps)
			{
				m_FailureCount++;
				return nullptr;
			}
			return m_Device->createHeap(d);
		}
		bool queryTopLevelAccelStructPrebuildInfo(const rt::AccelStructDesc& desc, uint32_t instanceCount, rt::AccelStructPrebuildInfo& outInfo) override
		{
			return m_Device->queryTopLevelAccelStructPrebuildInfo(desc, instanceCount, outInfo);
		}
		TextureHandle createTexture(const TextureDesc& d) override
		{
			if (!m_FailedTexture.empty() && d.debugName == m_FailedTexture)
			{
				m_FailureCount++;
				return nullptr;
			}
			return m_Device->createTexture(d);
		}
		MemoryRequirements getTextureMemoryRequirements(ITexture* texture) override
		{
			return m_Device->getTextureMemoryRequirements(texture);
		}
		bool bindTextureMemory(ITexture* texture, IHeap* heap, uint64_t offset) override
		{
			return m_Device->bindTextureMemory(texture, heap, offset);
		}
		TextureHandle createHandleForNativeTexture(ObjectType objectType, Object texture, const TextureDesc& desc) override
		{
			return m_Device->createHandleForNativeTexture(objectType, texture, desc);
		}
		StagingTextureHandle createStagingTexture(const TextureDesc& d, CpuAccessMode cpuAccess) override
		{
			return m_Device->createStagingTexture(d, cpuAccess);
		}
		void* mapStagingTexture(IStagingTexture* tex, const TextureSlice& slice, CpuAccessMode cpuAccess, size_t* outRowPitch) override
		{
			return m_Device->mapStagingTexture(tex, slice, cpuAccess, outRowPitch);
		}
		void unmapStagingTexture(IStagingTexture* tex) override
		{
			m_Device->unmapStagingTexture(tex);
		}
		void getTextureTiling(ITexture* texture, uint32_t* numTiles, PackedMipDesc* desc, TileShape* tileShape, uint32_t* subresourceTilingsNum, SubresourceTiling* subresourceTilings) override
		{
			m_Device->getTextureTiling(texture, numTiles, desc, tileShape, subresourceTilingsNum, subresourceTilings);
		}
		void updateTextureTileMappings(ITexture* texture, const TextureTilesMapping* tileMappings, uint32_t numTileMappings, CommandQueue executionQueue) override
		{
			m_Device->updateTextureTileMappings(texture, tileMappings, numTileMappings, executionQueue);
		}
		SamplerFeedbackTextureHandle createSamplerFeedbackTexture(ITexture* pairedTexture, const SamplerFeedbackTextureDesc& desc) override
		{
			return m_Device->createSamplerFeedbackTexture(pairedTexture, desc);
		}
		SamplerFeedbackTextureHandle createSamplerFeedbackForNativeTexture(ObjectType objectType, Object texture, ITexture* pairedTexture) override
		{
			return m_Device->createSamplerFeedbackForNativeTexture(objectType, texture, pairedTexture);
		}
		BufferHandle createBuffer(const BufferDesc& d) override
		{
			if (!m_FailedBuffer.empty() && d.debugName == m_FailedBuffer)
			{
				m_FailureCount++;
				return nullptr;
			}
			return m_Device->createBuffer(d);
		}
		void* mapBuffer(IBuffer* buffer, CpuAccessMode cpuAccess) override
		{
			return m_Device->mapBuffer(buffer, cpuAccess);
		}
		void unmapBuffer(IBuffer* buffer) override
		{
			m_Device->unmapBuffer(buffer);
		}
		MemoryRequirements getBufferMemoryRequirements(IBuffer* buffer) override
		{
			return m_Device->getBufferMemoryRequirements(buffer);
		}
		bool bindBufferMemory(IBuffer* buffer, IHeap* heap, uint64_t offset) override
		{
			return m_Device->bindBufferMemory(buffer, heap, offset);
		}
		BufferHandle createHandleForNativeBuffer(ObjectType objectType, Object buffer, const BufferDesc& desc) override
		{
			return m_Device->createHandleForNativeBuffer(objectType, buffer, desc);
		}
		ShaderHandle createShader(const ShaderDesc& d, const void* binary, size_t binarySize) override
		{
			return m_Device->createShader(d, binary, binarySize);
		}
		ShaderHandle createShaderSpecialization(IShader* baseShader, const ShaderSpecialization* constants, uint32_t numConstants) override
		{
			return m_Device->createShaderSpecialization(baseShader, constants, numConstants);
		}
		ShaderLibraryHandle createShaderLibrary(const void* binary, size_t binarySize) override
		{
			return m_Device->createShaderLibrary(binary, binarySize);
		}
		SamplerHandle createSampler(const SamplerDesc& d) override
		{
			return m_Device->createSampler(d);
		}
		InputLayoutHandle createInputLayout(const VertexAttributeDesc* d, uint32_t attributeCount, IShader* vertexShader) override
		{
			return m_Device->createInputLayout(d, attributeCount, vertexShader);
		}
		EventQueryHandle createEventQuery() override
		{
			return m_Device->createEventQuery();
		}
		void setEventQuery(IEventQuery* query, CommandQueue queue) override
		{
			m_Device->setEventQuery(query, queue);
		}
		bool pollEventQuery(IEventQuery* query) override
		{
			return m_Device->pollEventQuery(query);
		}
		void waitEventQuery(IEventQuery* query) override
		{
			m_Device->waitEventQuery(query);
		}
		void resetEventQuery(IEventQuery* query) override
		{
			m_Device->resetEventQuery(query);
		}
		TimerQueryHandle createTimerQuery() override
		{
			return m_Device->createTimerQuery();
		}
		bool pollTimerQuery(ITimerQuery* query) override
		{
			return m_Device->pollTimerQuery(query);
		}
		float getTimerQueryTime(ITimerQuery* query) override
		{
			return m_Device->getTimerQueryTime(query);
		}
		void resetTimerQuery(ITimerQuery* query) override
		{
			m_Device->resetTimerQuery(query);
		}
		GraphicsAPI getGraphicsAPI() override
		{
			return m_Device->getGraphicsAPI();
		}
		FramebufferHandle createFramebuffer(const FramebufferDesc& desc) override
		{
			return m_Device->createFramebuffer(desc);
		}
		GraphicsPipelineHandle createGraphicsPipeline(const GraphicsPipelineDesc& desc, FramebufferInfo const& fbinfo) override
		{
			return m_Device->createGraphicsPipeline(desc, fbinfo);
		}
		GraphicsPipelineHandle createGraphicsPipeline(const GraphicsPipelineDesc& desc, IFramebuffer* fb) override
		{
			return m_Device->createGraphicsPipeline(desc, fb->getFramebufferInfo());
		}
		ComputePipelineHandle createComputePipeline(const ComputePipelineDesc& desc) override
		{
			return m_Device->createComputePipeline(desc);
		}
		MeshletPipelineHandle createMeshletPipeline(const MeshletPipelineDesc& desc, FramebufferInfo const& fbinfo) override
		{
			return m_Device->createMeshletPipeline(desc, fbinfo);
		}
		MeshletPipelineHandle createMeshletPipeline(const MeshletPipelineDesc& desc, IFramebuffer* fb) override
		{
			return m_Device->createMeshletPipeline(desc, fb->getFramebufferInfo());
		}
		rt::PipelineHandle createRayTracingPipeline(const rt::PipelineDesc& desc) override
		{
			return m_Device->createRayTracingPipeline(desc);
		}
		BindingLayoutHandle createBindingLayout(const BindingLayoutDesc& desc) override
		{
			return m_Device->createBindingLayout(desc);
		}
		BindingLayoutHandle createBindlessLayout(const BindlessLayoutDesc& desc) override
		{
			return m_Device->createBindlessLayout(desc);
		}
		BindingSetHandle createBindingSet(const BindingSetDesc& desc, IBindingLayout* layout) override
		{
			return m_Device->createBindingSet(desc, layout);
		}
		DescriptorTableHandle createDescriptorTable(IBindingLayout* layout) override
		{
			return m_Device->createDescriptorTable(layout);
		}
		void resizeDescriptorTable(IDescriptorTable* descriptorTable, uint32_t newSize, bool keepContents) override
		{
			m_Device->resizeDescriptorTable(descriptorTable, newSize, keepContents);
		}
		bool writeDescriptorTable(IDescriptorTable* descriptorTable, const BindingSetItem& item) override
		{
			return m_Device->writeDescriptorTable(descriptorTable, item);
		}
		rt::OpacityMicromapHandle createOpacityMicromap(const rt::OpacityMicromapDesc& desc) override
		{
			return m_Device->createOpacityMicromap(desc);
		}
		rt::AccelStructHandle createAccelStruct(const rt::AccelStructDesc& desc) override
		{
			return m_Device->createAccelStruct(desc);
		}
		MemoryRequirements getAccelStructMemoryRequirements(rt::IAccelStruct* as) override
		{
			return m_Device->getAccelStructMemoryRequirements(as);
		}
		rt::cluster::OperationSizeInfo getClusterOperationSizeInfo(const rt::cluster::OperationParams& params) override
		{
			return m_Device->getClusterOperationSizeInfo(params);
		}
		bool bindAccelStructMemory(rt::IAccelStruct* as, IHeap* heap, uint64_t offset) override
		{
			return m_Device->bindAccelStructMemory(as, heap, offset);
		}
		CommandListHandle createCommandList(const CommandListParameters& params) override
		{
			return m_Device->createCommandList(params);
		}
		uint64_t executeCommandLists(ICommandList* const* pCommandLists, size_t numCommandLists, CommandQueue executionQueue) override
		{
			return m_Device->executeCommandLists(pCommandLists, numCommandLists, executionQueue);
		}
		void queueWaitForCommandList(CommandQueue waitQueue, CommandQueue executionQueue, uint64_t instance) override
		{
			m_Device->queueWaitForCommandList(waitQueue, executionQueue, instance);
		}
		bool waitForIdle() override
		{
			return m_Device->waitForIdle();
		}
		CommandListLifetimeTrackerHandle createCommandListLifetimeTracker(CommandQueue executionQueue) override
		{
			return m_Device->createCommandListLifetimeTracker(executionQueue);
		}
		void runGarbageCollection() override
		{
			m_Device->runGarbageCollection();
		}
		bool queryFeatureSupport(Feature feature, void* pInfo, size_t infoSize) override
		{
			return m_Device->queryFeatureSupport(feature, pInfo, infoSize);
		}
		FormatSupport queryFormatSupport(Format format) override
		{
			return m_Device->queryFormatSupport(format);
		}
		coopvec::DeviceFeatures queryCoopVecFeatures() override
		{
			return m_Device->queryCoopVecFeatures();
		}
		coopvec::MatMulFormatSupport queryCoopVecMatMulFormatSupport(const coopvec::MatMulFormatCombo& combination) override
		{
			return m_Device->queryCoopVecMatMulFormatSupport(combination);
		}
		coopvec::TrainingFormatSupport queryCoopVecTrainingFormatSupport(coopvec::DataType componentType) override
		{
			return m_Device->queryCoopVecTrainingFormatSupport(componentType);
		}
		size_t getCoopVecMatrixSize(coopvec::DataType type, coopvec::MatrixLayout layout, int rows, int columns) override
		{
			return m_Device->getCoopVecMatrixSize(type, layout, rows, columns);
		}
		Object getNativeQueue(ObjectType objectType, CommandQueue queue) override
		{
			return m_Device->getNativeQueue(objectType, queue);
		}
		IMessageCallback* getMessageCallback() override
		{
			return m_Device->getMessageCallback();
		}
		bool isAftermathEnabled() override
		{
			return m_Device->isAftermathEnabled();
		}
		AftermathCrashDumpHelper& getAftermathCrashDumpHelper() override
		{
			return m_Device->getAftermathCrashDumpHelper();
		}

	private:
		DeviceHandle m_Device;
		std::string m_FailedTexture;
		std::string m_FailedBuffer;
		uint32_t m_FailureCount = 0;
		bool m_FailHeaps = false;
	};
}
