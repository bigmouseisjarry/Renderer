#pragma once

#include "VulkanUtil.h"
#include "VulkanRHIResource.h"
#include "Function/Render/RHI/RHI.h"
#include "Function/Render/RHI/RHIResource.h"
#include "Function/Render/RHI/RHIStructs.h"
#include "Platform/HAL/Mutex.h"

#include <memory>
#include <volk.h>
// VulkanClusterNV.h shim已删——volk升级至369（原274无VK_NV_cluster_acceleration_structure
// 声明，shim全套自备）；本SDK头（vulkan_core.h 341）自带官方声明，volk按扩展宏自动挂载入口指针
#include <vma.h>
#include <array>
#include <cstdint>
#include <vector>

#define VULKAN_VERSION VK_API_VERSION_1_3

class VulkanRHICommandContextImmediate;

class VulkanRHIBackend : public RHIBackend
{
public:
    VulkanRHIBackend() = delete;

    VulkanRHIBackend(const RHIBackendInfo& info);

    virtual void Tick() override final;

    virtual void Destroy() override final;

    //ImGui ////////////////////////////////////////////////////////////////////////////////////////////////////////

    // virtual void InitImGui(GLFWwindow* window) override final;

    virtual void InitImGui(SDL_Window* window) override final;

    //基本资源 ////////////////////////////////////////////////////////////////////////////////////////////////////////

    virtual RHIQueueRef GetQueue(const RHIQueueInfo& info) override final;

    // virtual RHISurfaceRef CreateSurface(GLFWwindow* window) override final;

    virtual RHISurfaceRef CreateSurface(SDL_Window* window) override final;

    virtual RHISwapchainRef CreateSwapChain(const RHISwapchainInfo& info) override final;

    virtual RHICommandPoolRef CreateCommandPool(const RHICommandPoolInfo& info) override final;

    virtual RHICommandContextRef CreateCommandContext(RHICommandPoolRef pool) override final;

    //缓冲，纹理，着色器，加速结构 ////////////////////////////////////////////////////////////////////////////////////////////////////////

    virtual RHIBufferRef CreateBuffer(const RHIBufferInfo& info) override final;

    virtual RHITextureRef CreateTexture(const RHITextureInfo& info) override final;

    virtual RHITextureViewRef CreateTextureView(const RHITextureViewInfo& info) override final;

    virtual RHISamplerRef CreateSampler(const RHISamplerInfo& info) override final;

    virtual RHIShaderRef CreateShader(const RHIShaderInfo& info) override final;

    virtual RHIShaderBindingTableRef CreateShaderBindingTable(const RHIShaderBindingTableInfo& info) override final;

    virtual RHITopLevelAccelerationStructureRef CreateTopLevelAccelerationStructure(const RHITopLevelAccelerationStructureInfo& info) override final;

    virtual RHIBottomLevelAccelerationStructureRef CreateBottomLevelAccelerationStructure(const RHIBottomLevelAccelerationStructureInfo& info) override final;

    // clasp/cblas工厂
    virtual RHIClusterAccelerationStructurePoolRef CreateClusterAccelerationStructuresNV(const RHIClusterAccelerationStructureInfoNV& info) override final;
    
    virtual RHIClusterBottomLevelStructureRef CreateClusterBottomLevelStructure(const RHIClusterBottomLevelStructureInfo& info) override final;

    // 薄顶盖host尺寸查询 + buffer设备地址
    virtual uint64_t QueryClusterBottomLevelBuildSizeNV(uint32_t maxTotalClusters, uint32_t maxClustersPerAS, uint64_t* outScratch = nullptr, uint32_t maxASCount = 1) override final;

    //根签名，描述符 ////////////////////////////////////////////////////////////////////////////////////////////////////////

    virtual RHIRootSignatureRef CreateRootSignature(const RHIRootSignatureInfo& info) override final;

    //管线状态 ////////////////////////////////////////////////////////////////////////////////////////////////////////

    virtual RHIGraphicsPipelineRef CreateGraphicsPipeline(const RHIGraphicsPipelineInfo& info) override final;

    virtual RHIDgcExecutionRef CreateDgcExecution(const RHIDgcExecutionInfo& info) override final;   // 段执行器

    virtual RHIComputePipelineRef CreateComputePipeline(const RHIComputePipelineInfo& info) override final;

    virtual RHIRayTracingPipelineRef CreateRayTracingPipeline(const RHIRayTracingPipelineInfo& info) override final;

    //同步 ////////////////////////////////////////////////////////////////////////////////////////////////////////

    virtual RHIFenceRef CreateFence(bool signaled = false) override final;

    virtual RHISemaphoreRef CreateSemaphore(bool isTimeline, uint64_t initialValue = 0) override final;

    // 渲染查询（GPU侧逐pass统计，实现见VulkanRHIResource.cpp的VulkanRHIRenderQuery）
    virtual RHIRenderQueryRef CreateRenderQuery(const RHIRenderQueryInfo& info) override final;

    //立即模式的命令接口 ////////////////////////////////////////////////////////////////////////////////////////////////////////

    virtual RHICommandListImmediateRef GetImmediateCommand() override final;

    std::shared_ptr<VulkanRHICommandContextImmediate> GetImmediateCommandContest();


public:
    inline VkInstance GetInstance() const               { return instance; }
    inline VkPhysicalDevice GetPhysicalDevice() const   { return physicalDevice; }
    inline VkDevice GetLogicalDevice() const            { return logicalDevice; }
    inline VmaAllocator GetMemoryAllocator() const      { return memoryAllocator; }
    inline VkDescriptorPool GetDescriptorPool() const   { return descriptorPool; }
    inline const std::vector<VkQueueFamilyProperties>& GetQueueFamilyProperties() const { return queueFamilyProperties; }

    // 每类型队列的族索引（-1=未分配）——CONCURRENT资源共享族集的默认来源
    inline int32_t GetQueueFamilyIndexOf(QueueType type) const { return queueIndices[type]; }

    VkPhysicalDeviceRayTracingPipelinePropertiesKHR GetRayTracingPipelineProperties() { return rayTracingPipelineProperties; }

    // NV cluster acceleration structure 属性
    // feature/扩展在CreateLogicalDevice启用）
    VkPhysicalDeviceClusterAccelerationStructurePropertiesNV GetClusterAccelerationStructureProperties() { return clusterAccelerationProperties; }

    // 管线可执行信息已启用（VK_KHR_pipeline_executable_properties；[PipelineStats]诊断的前提）
    bool GetPipelineExecutableInfo() const { return pipelineExecutableInfo; }

    // maintenance5已启用（★12-15 VUID刀：DGC的required依赖01387+INDIRECT_BINDABLE旗标载体
    // VkPipelineCreateFlags2CreateInfo的宿主——图形管线pNext按此门挂flags2）
    bool GetMaintenance5Enabled() const { return maintenance5Enabled; }

private:

    // 实例
    VkInstance instance;
    VkDebugUtilsMessengerEXT debugMessenger;
    std::vector<VkLayerProperties> availableLayers;

    // 物理设备
    VkPhysicalDevice physicalDevice;
    VkPhysicalDeviceProperties properties;
    VkPhysicalDeviceFeatures features;
    VkPhysicalDeviceMemoryProperties memoryProperties;
    VkPhysicalDeviceSamplerFilterMinmaxProperties filterMinmaxProperties;           //采样器特性
    VkPhysicalDeviceRayTracingPipelinePropertiesKHR rayTracingPipelineProperties;   //光追特性
    std::vector<std::string> supportedExtensions;                                   //支持的全部扩展名
    VkPhysicalDeviceClusterAccelerationStructurePropertiesNV clusterAccelerationProperties{};   //对齐/上限属性（properties2链）

    // 逻辑设备
    VkDevice logicalDevice;

    // 队列
    std::vector<VkQueueFamilyProperties> queueFamilyProperties;
	std::array<int32_t, QUEUE_TYPE_MAX_ENUM> queueIndices; // 每类型对应的族索引（-1表示未分配）
    std::vector<uint32_t> allocatedQueueCounts;   // 每族实际向设备请求的队列数（CreateQueues取模上限）
    std::array<std::array<RHIQueueRef, MAX_QUEUE_CNT>, QUEUE_TYPE_MAX_ENUM> queues; //预创建的所有队列

    // 内存分配
    VmaAllocator memoryAllocator;

    // 描述符池
    VkDescriptorPool descriptorPool;

    // 立即模式命令队列
    RHICommandContextImmediateRef immediateCommandContext;
    RHICommandListImmediateRef immediateCommand;

    // 同步
    MutexRef sync;

    // 是否已初始化ImGui，用于析构时释放资源
    bool initImGui = false;

    // 管线可执行信息（诊断开关开启且设备支持扩展时为true）
    bool pipelineExecutableInfo = false;

    // maintenance5（★12-15 VUID刀：随DGC扩展同入=01387依赖；图形管线flags2旗标载体）
    bool maintenance5Enabled = false;

    void CreateInstance();
    void CreatePhysicalDevice();
    void CreateLogicalDevice();
    void CreateQueues();
    void CreateMemoryAllocator();
    void CreateDescriptorPool(); 
    void CreateImmediateCommand(); 

    friend class VulkanRHIRootSignature;    // 调用RegisterResource
};


class VulkanRHICommandContext : public RHICommandContext
{        
public:                
    VulkanRHICommandContext(RHICommandPoolRef pool, const VulkanRHIBackend& backend);

    virtual void Destroy() override final;

    virtual void BeginCommand() override final;

	virtual void EndCommand() override final;

    virtual void Submit(const RHIQueueSubmitBatch& batch, const std::vector<RHICommandContextRef>& contexts) override final;

    virtual void TextureBarrier(const RHITextureBarrier& barrier) override final;

    virtual void BufferBarrier(const RHIBufferBarrier& barrier) override final;

    virtual void CopyTextureToBuffer(RHITextureRef src, TextureSubresourceLayers srcSubresource, RHIBufferRef dst, uint64_t dstOffset) override final;

    virtual void CopyBufferToTexture(RHIBufferRef src, uint64_t srcOffset, RHITextureRef dst, TextureSubresourceLayers dstSubresource) override final;

    virtual void CopyBuffer(RHIBufferRef src, uint64_t srcOffset, RHIBufferRef dst, uint64_t dstOffset, uint64_t size) override final;

    virtual void CopyTexture(RHITextureRef src, TextureSubresourceLayers srcSubresource, RHITextureRef dst, TextureSubresourceLayers dstSubresource) override final;

    virtual void BlitTexture(RHITextureRef src, TextureSubresourceLayers srcSubresource, RHITextureRef dst, TextureSubresourceLayers dstSubresource, FilterType filter = FILTER_TYPE_NEAREST) override final;   // 12-07实验

    virtual void GenerateMips(RHITextureRef src) override final;

    virtual void BuildTopLevelAccelerationStructure(RHITopLevelAccelerationStructureRef tlas, const std::vector<RHIAccelerationStructureInstanceInfo>& instances) override final;

    virtual void BuildClusterBottomLevelStructuresNV(const RHIClusterBottomLevelBuildInfoNV& buildInfo) override final;

    virtual void PushEvent(const std::string& name, Color3 color) override final;

	virtual void PopEvent() override final;

	virtual void BeginRendering(const RHIRenderingInfo& rendering) override final;

	virtual void EndRendering() override final;

    virtual void SetViewport(Offset2D min, Offset2D max) override final;

    virtual void SetScissor(Offset2D min, Offset2D max) override final;

    virtual void ClearScissors(const std::vector<ClearAttachment>& attachments, const std::vector<Rect2D>& scissors, uint32_t baseArrayLayer, uint32_t layerCount) override final;

    virtual void SetDepthBias(float constantBias, float slopeBias, float clampBias) override final;

    virtual void SetLineWidth(float width) override final;

    virtual void SetGraphicsPipeline(RHIGraphicsPipelineRef graphicsPipeline) override final;

    virtual void SetComputePipeline(RHIComputePipelineRef computePipeline) override final;	

    virtual void SetRayTracingPipeline(RHIRayTracingPipelineRef rayTracingPipeline) override final;

    virtual void PushConstants(void* data, uint16_t size, ShaderFrequency frequency) override final;

    virtual void BindDescriptorSet(RHIDescriptorSetRef descriptor, uint32_t set) override final;

    virtual void BindVertexBuffer(RHIBufferRef vertexBuffer, uint32_t streamIndex, uint32_t offset) override final;

    virtual void BindIndexBuffer(RHIBufferRef indexBuffer, uint32_t offset) override final;

	virtual void Dispatch(uint32_t groupCountX, uint32_t groupCountY, uint32_t groupCountZ) override final;

	virtual void DispatchIndirect(RHIBufferRef argumentBuffer, uint32_t argumentOffset) override final;

    virtual void TraceRays(uint32_t groupCountX, uint32_t groupCountY, uint32_t groupCountZ) override final;

    virtual void Draw(uint32_t vertexCount, uint32_t instanceCount, uint32_t firstVertex, uint32_t firstInstance) override final;

    virtual void DrawIndexed(uint32_t indexCount, uint32_t instanceCount, uint32_t firstIndex, uint32_t vertexOffset, uint32_t firstInstance) override final;

    virtual void DrawIndirect(RHIBufferRef argumentBuffer, uint32_t offset, uint32_t drawCount) override final;

    virtual void ExecuteGeneratedCommandsEXT(const RHIGeneratedCommandsInfoEXT& info) override final; 

    virtual void DrawIndexedIndirect(RHIBufferRef argumentBuffer, uint32_t offset, uint32_t drawCount) override final;

    virtual void* RawHandle() override final { return handle; }

    //ImGui /////////////////////////////////////////////////////////////////////////////////////

    // 已经不再需要
    virtual void ImGuiCreateFontsTexture() override final;

    virtual void ImGuiRenderDrawData(ImGuiDrawFunc func) override final;

    const VkCommandBuffer& GetHandle() { return handle; }


private:
    VkCommandBuffer handle;
    VulkanRHICommandPool* pool;

    // VulkanRHIRenderPass* renderPass;                // 运行时状态，随指令变化
    VulkanRHIGraphicsPipeline* graphicsPipeline;
    VulkanRHIComputePipeline* computePipeline;
    VulkanRHIRayTracingPipeline* rayTraycingPipeline;

    VkPipelineLayout GetCuttentPipelineLayout();
    VkPipelineBindPoint GetCuttentBindingPoint();
};

class VulkanRHICommandContextImmediate : public RHICommandContextImmediate 
{
public:
    VulkanRHICommandContextImmediate(VulkanRHIBackend& backend);

    virtual void Flush() override final;

    virtual void TextureBarrier(const RHITextureBarrier& barrier) override final;

    virtual void BufferBarrier(const RHIBufferBarrier& barrier) override final;

    virtual void CopyTextureToBuffer(RHITextureRef src, TextureSubresourceLayers srcSubresource, RHIBufferRef dst, uint64_t dstOffset) override final;

    virtual void CopyBufferToTexture(RHIBufferRef src, uint64_t srcOffset, RHITextureRef dst, TextureSubresourceLayers dstSubresource) override final;

    virtual void CopyBuffer(RHIBufferRef src, uint64_t srcOffset, RHIBufferRef dst, uint64_t dstOffset, uint64_t size) override final;

    virtual void CopyTexture(RHITextureRef src, TextureSubresourceLayers srcSubresource, RHITextureRef dst, TextureSubresourceLayers dstSubresource) override final;

    virtual void BlitTexture(RHITextureRef src, TextureSubresourceLayers srcSubresource, RHITextureRef dst, TextureSubresourceLayers dstSubresource, FilterType filter = FILTER_TYPE_NEAREST) override final;   // 12-07实验

    virtual void GenerateMips(RHITextureRef src) override final;

    VkCommandBuffer GetHandle() { return handle; }

private:
    void BeginSingleTimeCommand();
    void EndSingleTimeCommand();
    
    RHIFenceRef fence;
    RHIQueueRef queue;
    RHICommandPoolRef commandPool;

    VkCommandBuffer handle;
    VkCommandBuffer oldHandle = VK_NULL_HANDLE;
    VkDevice device;
};