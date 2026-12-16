#pragma once

#include "Function/Render/RHI/RHIResource.h"
#include "Function/Render/RHI/RHIStructs.h"

#include <volk.h>
#include <SDL3/SDL.h>
#include <vma.h>
#include <cstdint>
#include <atomic>
#include <memory>
#include <string>
#include <vector>

class VulkanRHIBackend;

//基本资源 ////////////////////////////////////////////////////////////////////////////////////////////////////////

class VulkanRHIQueue : public RHIQueue
{
public:

	VulkanRHIQueue(const RHIQueueInfo& info, VkQueue queue, uint32_t queueFamilyIndex) 
	: RHIQueue(info)
	, handle(queue) 
	, queueFamilyIndex(queueFamilyIndex)
	{}

	virtual void WaitIdle() override final { vkQueueWaitIdle(handle); }
	virtual void* RawHandle() override final { return handle; };
	virtual uint32_t GetFamilyIndex() const override final { return queueFamilyIndex; }

	const VkQueue& GetHandle() { return handle; }
	uint32_t GetQueueFamilyIndex() { return queueFamilyIndex; }

private:
	VkQueue handle;
	uint32_t queueFamilyIndex;
};

class VulkanRHISurface : public RHISurface
{
public:
	// glfw的Surface
	// VulkanRHISurface(GLFWwindow* window, VulkanRHIBackend& backend);

	// sdl的Surface
	VulkanRHISurface(SDL_Window* window, VulkanRHIBackend& backend);

	const VkSurfaceKHR& GetHandle() { return handle; }

	virtual void Destroy() override final;

private:
	VkSurfaceKHR handle;
};

class VulkanRHISwapchain : public RHISwapchain
{
public:
	VulkanRHISwapchain(const RHISwapchainInfo& info, VulkanRHIBackend& backend);

	virtual uint32_t GetCurrentFrameIndex() override final { return currentIndex; }
	virtual RHITextureRef GetTexture(uint32_t index) override final { return textures[index]; }
	virtual RHITextureRef GetNewFrame(RHIFenceRef fence, RHISemaphoreRef signalSemaphore) override final;
	virtual void Present(RHISemaphoreRef waitSemaphore) override final;

	const VkSwapchainKHR& GetHandle() { return handle; }

	virtual void Destroy() override final;
	virtual void* RawHandle() override final { return handle; };

private:
	VkSwapchainKHR handle;
	VkSurfaceFormatKHR surfaceFormat;
	VkPresentModeKHR presentMode;

	std::vector<VkImage> images;
	VkFormat imageFormat;
	VkExtent2D imageExtent;

	VkSurfaceCapabilitiesKHR capabilities;
	std::vector<VkSurfaceFormatKHR> availableFormats;
    std::vector<VkPresentModeKHR> availablePresentModes;

	std::vector<RHITextureRef> textures;
	uint32_t currentIndex;

	VkSurfaceFormatKHR ChooseSwapSurfaceFormat(VkFormat targetFormat);
    VkPresentModeKHR ChooseSwapPresentMode();
    VkExtent2D ChooseSwapExtent();
};

class VulkanRHICommandPool : public RHICommandPool
{
public:
	VulkanRHICommandPool(const RHICommandPoolInfo& info, VulkanRHIBackend& backend);

	RHIQueueRef GetQueue() { return info.queue; }

	const VkCommandPool& GetHandle() { return handle; }

	virtual void Destroy() override final;
	virtual void* RawHandle() override final { return handle; };

private:
	VkCommandPool handle;
};

//缓冲，纹理，着色器，加速结构 ////////////////////////////////////////////////////////////////////////////////////////////////////////

class VulkanRHIBuffer : public RHIBuffer
{
public:
	VulkanRHIBuffer(const RHIBufferInfo& info, VulkanRHIBackend& backend);

	const VkBuffer& GetHandle() { return handle; }

	virtual void* Map() override final;
	virtual void UnMap() override final;

	virtual void SetDebugName(const std::string& name) override final;

	// BDA设备地址
	virtual uint64_t GetAddress() const override final;

	virtual void Destroy() override final;
	virtual void* RawHandle() override final { return handle; };

private:
	VkBuffer handle;

	VmaAllocation allocation;
	VmaAllocationInfo allocationInfo;

	bool mapped = false;
	void* pointer = nullptr;
};

class VulkanRHITexture : public RHITexture
{
public:
	VulkanRHITexture(const RHITextureInfo& info, VulkanRHIBackend& backend, VkImage image = VK_NULL_HANDLE);

	const VkImage& GetHandle() { return handle; }

	virtual void SetDebugName(const std::string& name) override final;

	virtual void Destroy() override final;
	virtual void* RawHandle() override final { return handle; };

private:
	VkImage handle;

	VmaAllocation allocation;
	VmaAllocationInfo allocationInfo;
};

class VulkanRHITextureView : public RHITextureView
{
public:
	VulkanRHITextureView(const RHITextureViewInfo& info, VulkanRHIBackend& backend);

	const VkImageView& GetHandle() { return handle; }

	virtual void Destroy() override final;
	virtual void* RawHandle() override final { return handle; };

private:
	VkImageView handle;
};

class VulkanRHISampler : public RHISampler
{
public:
	VulkanRHISampler(const RHISamplerInfo& info, VulkanRHIBackend& backend);

	const VkSampler& GetHandle() { return handle; }

	virtual void Destroy() override final;
	virtual void* RawHandle() override final { return handle; };

private:
	VkSampler handle;
};

class VulkanRHIShader : public RHIShader
{
public:
	VulkanRHIShader(const RHIShaderInfo& info, VulkanRHIBackend& backend);

	VkPipelineShaderStageCreateInfo GetShaderStageCreateInfo();

	const VkShaderModule& GetHandle() { return handle; }

	virtual void Destroy() override final;
	virtual void* RawHandle() override final { return handle; };

private:
	VkShaderModule handle;
};

class VulkanRHIShaderBindingTable : public RHIShaderBindingTable
{
public:
	VulkanRHIShaderBindingTable(const RHIShaderBindingTableInfo& info, VulkanRHIBackend& backend);

	const std::vector<VkPipelineShaderStageCreateInfo>& GetStages() { return stages; }
	const std::vector<VkRayTracingShaderGroupCreateInfoKHR>& GetGroups() { return groups; }

	uint32_t GetRayGenGroupSize()	{ return rayGenGroupSize; }
	uint32_t GetHitGroupSize()		{ return hitGroupSize; }
	uint32_t GetRayMissGroupSize()	{ return rayMissGroupSize; }

	const std::string& GetDebugName() const { return debugName; }    //诊断命名（首个raygen shader的名）

	virtual void Destroy() override final;

private:
    std::vector<VkPipelineShaderStageCreateInfo>        stages;
    std::vector<VkRayTracingShaderGroupCreateInfoKHR>   groups;
	uint32_t rayGenGroupSize = 0;
	uint32_t hitGroupSize = 0;
	uint32_t rayMissGroupSize = 0;
	std::string debugName;
};

class VulkanRHITopLevelAccelerationStructure : public RHITopLevelAccelerationStructure
{
	friend class VulkanRHICommandContext;

public:
	VulkanRHITopLevelAccelerationStructure(const RHITopLevelAccelerationStructureInfo& info, VulkanRHIBackend& backend);

	const VkAccelerationStructureKHR& GetHandle() 	{ return handle; }
	virtual uint64_t GetAddress() override final 			{ return address; }

	virtual RHIBufferRef GetStorageBuffer() const override final { return accelerationStructureBuffer; }
	virtual RHIBufferRef GetInstanceBuffer() const override final { return instanceBuffer; }   // GPU patch CS的目标

	virtual void Destroy() override final;
	virtual void* RawHandle() override final { return handle; };

private:
	VkAccelerationStructureKHR handle = VK_NULL_HANDLE;
	VkDeviceAddress address;
	RHIBufferRef accelerationStructureBuffer;	// 加速结构占用的内存
	RHIBufferRef instanceBuffer;				// 实例信息内存
	RHIBufferRef scratchBuffer;					// 构建临时内存
};

class VulkanRHIBottomLevelAccelerationStructure : public RHIBottomLevelAccelerationStructure
{
public:
	VulkanRHIBottomLevelAccelerationStructure(const RHIBottomLevelAccelerationStructureInfo& info, VulkanRHIBackend& backend);

	const VkAccelerationStructureKHR& GetHandle() 	{ return handle; }
	virtual VkDeviceAddress GetAddress() override 				{ return address; }

	virtual void Destroy() override final;
	virtual void* RawHandle() override final { return handle; };

private:
	VkAccelerationStructureKHR handle;
	VkDeviceAddress address;
	RHIBufferRef accelerationStructureBuffer;	// 加速结构占用的内存
};

// clasp
class VulkanRHIClusterAccelerationStructurePool : public RHIClusterAccelerationStructurePool
{
public:
	VulkanRHIClusterAccelerationStructurePool(const RHIClusterAccelerationStructureInfoNV& info, VulkanRHIBackend& backend);

	virtual uint64_t GetClusterAddress(uint32_t i) const override final { return clusterAddresses[i]; }
	virtual uint32_t GetClusterCount() const override final { return (uint32_t)clusterAddresses.size(); }
	virtual RHIBufferRef GetPoolBuffer() const override final { return poolBuffer; }

private:
	RHIBufferRef poolBuffer;			// 池宿主（AS内存；EXPLICIT固定stride）
	RHIBufferRef indexSourceBuffer;		// u32索引暂存保活镜像（build直引，消费后自持——保守保活原状）
	RHIBufferRef geometryFlagsBuffer;	// per-tri packed flags（build输入，同上保活）
	std::vector<uint64_t> clusterAddresses;
};

// cblas
class VulkanRHIClusterBottomLevelStructure : public RHIClusterBottomLevelStructure
{
public:
	VulkanRHIClusterBottomLevelStructure(const RHIClusterBottomLevelStructureInfo& info, VulkanRHIBackend& backend);

	virtual uint64_t GetAddress() override final { return address; }
	virtual uint64_t GetSize() const override final { return info.size; }

	virtual void Destroy() override final;
	virtual void* RawHandle() override final { return handle; };

private:
	VkAccelerationStructureKHR handle = VK_NULL_HANDLE;
	VkDeviceAddress address = 0;
	RHIBufferRef arenaBuffer;			// 合并池宿主引用（保活——carve所在buffer不得悬空）
};

//根签名，描述符 ////////////////////////////////////////////////////////////////////////////////////////////////////////

class VulkanRHIRootSignature : public RHIRootSignature
{
public:
	struct SetInfo
	{
		std::vector<VkDescriptorSetLayoutBinding> bindings;
		VkDescriptorSetLayout layout;
	};

	VulkanRHIRootSignature(const RHIRootSignatureInfo& info, VulkanRHIBackend& backend);

	virtual RHIDescriptorSetRef CreateDescriptorSet(uint32_t set) override final;

	const std::vector<SetInfo>& GetSetInfos() { return setInfos; }

	virtual void Destroy() override final;

private:
	std::vector<SetInfo> setInfos;
};

class VulkanRHIDescriptorSet : public RHIDescriptorSet
{
public:
	VulkanRHIDescriptorSet(VkDescriptorSetLayout setLayout, VulkanRHIBackend& backend);

	virtual RHIDescriptorSet& UpdateDescriptor(const RHIDescriptorUpdateInfo& descriptorUpdateInfo) override final;

	const VkDescriptorSet& GetHandle() { return handle; }

	virtual void Destroy() override final;
	virtual void* RawHandle() override final { return handle; };

private:
	VkDescriptorSet handle;
};

//管线状态 ////////////////////////////////////////////////////////////////////////////////////////////////////////

class VulkanRHIGraphicsPipeline : public RHIGraphicsPipeline
{
public:
	// VulkanRHIGraphicsPipeline(const RHIGraphicsPipelineInfo& info, VulkanRHIBackend& backend);
	// 这是rendering的图形管线实现
	VulkanRHIGraphicsPipeline(const RHIGraphicsPipelineInfo& info, VulkanRHIBackend& backend);

	VkPipelineLayout GetPipelineLayout() { return pipelineLayout; }

	const VkPipeline& GetHandle() { return handle; }

	void Bind(VkCommandBuffer commandBuffer);

	virtual void Destroy() override final;
	virtual void* RawHandle() override final { return handle; };

private:
	VkPipeline handle;
	VkPipelineLayout pipelineLayout;

	std::vector<VkVertexInputBindingDescription> bindingDescriptions;
	std::vector<VkVertexInputAttributeDescription> attributeDescriptions;
	std::vector<VkPipelineColorBlendAttachmentState> blendStates;

	// 默认开启的动态设置状态
	std::vector<VkDynamicState> dynamicStates = 
    {
        VK_DYNAMIC_STATE_VIEWPORT,
        VK_DYNAMIC_STATE_SCISSOR,
		VK_DYNAMIC_STATE_LINE_WIDTH,
		VK_DYNAMIC_STATE_VERTEX_INPUT_EXT,
		VK_DYNAMIC_STATE_DEPTH_BIAS,
        // VK_DYNAMIC_STATE_BLEND_CONSTANTS,
        // VK_DYNAMIC_STATE_DEPTH_BOUNDS,
        // VK_DYNAMIC_STATE_STENCIL_REFERENCE
    };

	VkPipelineVertexInputStateCreateInfo GetInputStateCreateInfo(const VertexInputStateInfo& vertexInputState);
    VkPipelineInputAssemblyStateCreateInfo GetPipelineInputAssemblyStateCreateInfo(const PrimitiveType& primitiveType);
    VkPipelineViewportStateCreateInfo GetPipelineViewportStateCreateInfo();
    VkPipelineRasterizationStateCreateInfo GetPipelineRasterizationStateCreateInfo(const RHIRasterizerStateInfo& rasterizerState);
    VkPipelineMultisampleStateCreateInfo GetPipelineMultisampleStateCreateInfo();
    VkPipelineColorBlendStateCreateInfo GetPipelineColorBlendStateCreateInfo(const RHIBlendStateInfo& blendState, uint32_t size);
    VkPipelineDepthStencilStateCreateInfo GetPipelineDepthStencilStateCreateInfo(const RHIDepthStencilStateInfo& depthStencilState);
	VkPipelineDynamicStateCreateInfo GetPipelineDynamicStateCreateInfo();
	VkPipelineRenderingCreateInfo GetPipelineAttachmentsCreateInfo(std::vector<VkFormat>& colorAttachmentFormatsVK,const std::array<RHIFormat, MAX_RENDER_TARGETS>& colorAttachmentFormats, RHIFormat depthStencilAttachmentFormat);

	void GetDynamicInputStateCreateInfo(const VertexInputStateInfo& vertexInputState);
	std::vector<VkVertexInputAttributeDescription2EXT> dynamicAttributeDescriptions;
    std::vector<VkVertexInputBindingDescription2EXT> dynamicBindingDescriptions;
};

class VulkanRHIComputePipeline : public RHIComputePipeline
{
public:
	VulkanRHIComputePipeline(const RHIComputePipelineInfo& info, VulkanRHIBackend& backend);

	VkPipelineLayout GetPipelineLayout() { return pipelineLayout; }

	const VkPipeline& GetHandle() { return handle; }

	void Bind(VkCommandBuffer commandBuffer);

	virtual void Destroy() override final;
	virtual void* RawHandle() override final { return handle; };

private:
	VkPipeline handle;
	VkPipelineLayout pipelineLayout;
};

// Dgc
class VulkanRHIDgcExecution : public RHIDgcExecution
{
public:
	VulkanRHIDgcExecution(const RHIDgcExecutionInfo& info, VulkanRHIBackend& backend);

	virtual void UpdatePipeline(uint32_t pipelineIndex, RHIGraphicsPipelineRef pipeline) override final;

	virtual RHIGraphicsPipelineRef GetInitialPipeline() const override final { return info.initialPipeline; }
	virtual RHIBufferRef GetPreprocessBuffer() const override final { return preprocessBuffer; }
	virtual uint64_t GetCommandsLayout() const override final { return (uint64_t)commandsLayout; }
	virtual uint64_t GetExecutionSet() const override final { return (uint64_t)executionSet; }
	virtual uint32_t GetMaxSequenceCount() const override final { return info.maxSequenceCount; }
	virtual uint32_t GetMaxDrawCount() const override final { return info.maxDrawCount; }
	virtual uint32_t GetStreamStride() const override final { return info.streamStride; }
	virtual uint32_t GetPreprocessSize() const override final { return preprocessSize; }

	virtual void Destroy() override final;

private:
	VkIndirectCommandsLayoutEXT commandsLayout = VK_NULL_HANDLE;
	VkIndirectExecutionSetEXT executionSet = VK_NULL_HANDLE;
	RHIBufferRef preprocessBuffer;
	uint32_t preprocessSize = 0;
	uint64_t slotMask = 0;      // write-once注册位图（≤capacity位）
};

class VulkanRHIRayTracingPipeline : public RHIRayTracingPipeline
{
public:
	VulkanRHIRayTracingPipeline(const RHIRayTracingPipelineInfo& info, VulkanRHIBackend& backend);

	VkPipelineLayout GetPipelineLayout() { return pipelineLayout; }

	const VkPipeline& GetHandle() { return handle; }
	const VkStridedDeviceAddressRegionKHR& GetRaygenRegion() 	{ return raygenRegion; }
	const VkStridedDeviceAddressRegionKHR& GetRayMissRegion() 	{ return missRegion; }
	const VkStridedDeviceAddressRegionKHR& GetHitRegion() 		{ return hitRegion; }
	const VkStridedDeviceAddressRegionKHR& GetCallableRegion() 	{ return callableRegion; }

	void Bind(VkCommandBuffer commandBuffer);

	// v2SBT record payload写入（基类契约，payloadSize=0为no-op）
	virtual void UpdateHitRecordPayload(const void* data, uint32_t recordCount) override final;
	virtual uint32_t GetHitRecordCount() const override final { return hitRecordCount; }

	virtual void Destroy() override final;
	virtual void* RawHandle() override final { return handle; };

private:
	void BuildShaderGroupHandle();
	VkStridedDeviceAddressRegionKHR raygenRegion{};
    VkStridedDeviceAddressRegionKHR missRegion{};
    VkStridedDeviceAddressRegionKHR hitRegion{};
    VkStridedDeviceAddressRegionKHR callableRegion{};   //TODO 还未实现

	RHIBufferRef shaderGroupHandleBuffer;	// 用于存储SBT的全部句柄+record payload

	uint32_t hitRecordCount = 0;        // v2hit区record铺设数（≥hit组数）
	uint32_t hitRecordPayloadSize = 0;  // 每record payload字节数（0=纯句柄形态）
	uint32_t hitRecordStride = 0;       // record步长（payload>0时=roundUp(句柄+payload, handleSize)）
	uint32_t hitRecordHandleOffset = 0; // record内句柄后的payload起始偏移

	VkPipeline handle;
	VkPipelineLayout pipelineLayout;
};

//同步 ////////////////////////////////////////////////////////////////////////////////////////////////////////

class VulkanRHIFence : public RHIFence
{
public:
	VulkanRHIFence(bool signaled, VulkanRHIBackend& backend);

	virtual void Wait() override final;

	const VkFence& GetHandle() { return handle; }

	virtual void Destroy() override final;
	virtual void* RawHandle() override final { return handle; };

private:
	VkFence handle;
};

class VulkanRHISemaphore : public RHISemaphore
{
public:
	VulkanRHISemaphore(VulkanRHIBackend& backend, bool isTimeline = false, uint64_t initialValue = 0);

	const VkSemaphore& GetHandle() { return handle; }
	bool IsTimeline() const { return isTimeline; }

	virtual void Destroy() override final;
	virtual void* RawHandle() override final { return handle; };

private:
	VkSemaphore handle;
	bool isTimeline = false;
};

//渲染查询 ////////////////////////////////////////////////////////////////////////////////////////////////////////

class VulkanRHIRenderQuery : public RHIRenderQuery
{
public:
	VulkanRHIRenderQuery(const RHIRenderQueryInfo& info, VulkanRHIBackend& backend);

	// 录制期打点：pass末尾GPU时间戳（BOTTOM_OF_PIPE保证按完成序单调；须在命令流录制中调用）。
	// 查询索引=(槽,队列)子区间内偏移——多队列各流索引都从0起，二维分区保证互不冲突
	virtual void WriteTimestamp(RHICommandListRef command, uint32_t slot, uint32_t queueIndex,
		uint32_t index, const std::string& passName) override final;

	// 帧首回读（fence->Wait()后调用）：读回上一帧该槽全部队列的打点。时长只在【同一队列子区间内】
	// 相邻打点间有效（跨队列时间戳并发交错，差值无意义）；各队列分别计算后合并Top10。
	// 节流：前2次+每30次输出1行
	virtual void ResolveFrame(uint32_t slot) override final;

	// 按pass名的跨帧执行耗时估计（EMA，仅exec对ts[2i+1]-ts[2i]不含等待；ResolveFrame持续
	// 更新，跨帧槽共享）。QueueSchedule的HEFT调度权重来源
	virtual double GetPassDurationMs(const std::string& passName, double fallbackMs) const override final;

	virtual void Destroy() override final;

private:
	// (槽,队列)子区间的池内基址
	uint32_t SubRangeBase(uint32_t slot, uint32_t queueIndex) const
	{
		return (slot * info.timing_queue_count + queueIndex) * info.timing_queries_per_queue;
	}

	VkDevice device = VK_NULL_HANDLE;                        // 池的创建/回读/重置/销毁（构造时从backend取，设备生命周期覆盖查询资源）
	VkQueryPool pool = VK_NULL_HANDLE;
	double periodNs = 1.0;                                   // timestampPeriod：tick→纳秒
	uint64_t resolveCounter = 0;                             // 回读节流计数
	std::vector<std::string> names;                          // slotCount*queueCount*perQueue，构造时定型（每pass独占下标，录制worker并发写安全）
	std::unique_ptr<std::atomic<uint32_t>[]> used;           // 每(槽,队列)已打点数（relaxed并发更新，回读时exchange清零）
	// pass名→{EMA耗时ms, 采样次数}（主线程串行访问：ResolveFrame更新+编译期查询，无需锁）
	std::unordered_map<std::string, std::pair<double, uint32_t>> passDurationEMA;
};



template<class T>
struct VulkanResourceTraits
{};

template<>
struct VulkanResourceTraits<RHISurface>
{
	typedef VulkanRHISurface ConcreteType;
	typedef std::shared_ptr<VulkanRHISurface> ConcretePointerType;
};

template<>
struct VulkanResourceTraits<RHIQueue>
{
	typedef VulkanRHIQueue ConcreteType;
	typedef std::shared_ptr<VulkanRHIQueue> ConcretePointerType;
};

template<>
struct VulkanResourceTraits<RHICommandPool>
{
	typedef VulkanRHICommandPool ConcreteType;
	typedef std::shared_ptr<VulkanRHICommandPool> ConcretePointerType;
};

template<>
struct VulkanResourceTraits<RHIBuffer>
{
	typedef VulkanRHIBuffer ConcreteType;
	typedef std::shared_ptr<VulkanRHIBuffer> ConcretePointerType;
};

template<>
struct VulkanResourceTraits<RHITexture>
{
	typedef VulkanRHITexture ConcreteType;
	typedef std::shared_ptr<VulkanRHITexture> ConcretePointerType;
};

template<>
struct VulkanResourceTraits<RHITextureView>
{
	typedef VulkanRHITextureView ConcreteType;
	typedef std::shared_ptr<VulkanRHITextureView> ConcretePointerType;
};

template<>
struct VulkanResourceTraits<RHISampler>
{
	typedef VulkanRHISampler ConcreteType;
	typedef std::shared_ptr<VulkanRHISampler> ConcretePointerType;
};

template<>
struct VulkanResourceTraits<RHIShader>
{
	typedef VulkanRHIShader ConcreteType;
	typedef std::shared_ptr<VulkanRHIShader> ConcretePointerType;
};

template<>
struct VulkanResourceTraits<RHIShaderBindingTable>
{
	typedef VulkanRHIShaderBindingTable ConcreteType;
	typedef std::shared_ptr<VulkanRHIShaderBindingTable> ConcretePointerType;
};

template<>
struct VulkanResourceTraits<RHIBottomLevelAccelerationStructure>
{
	typedef VulkanRHIBottomLevelAccelerationStructure ConcreteType;
	typedef std::shared_ptr<VulkanRHIBottomLevelAccelerationStructure> ConcretePointerType;
};

template<>
struct VulkanResourceTraits<RHITopLevelAccelerationStructure>
{
	typedef VulkanRHITopLevelAccelerationStructure ConcreteType;
	typedef std::shared_ptr<VulkanRHITopLevelAccelerationStructure> ConcretePointerType;
};

template<>
struct VulkanResourceTraits<RHIRootSignature>
{
	typedef VulkanRHIRootSignature ConcreteType;
	typedef std::shared_ptr<VulkanRHIRootSignature> ConcretePointerType;
};

template<>
struct VulkanResourceTraits<RHIDescriptorSet>
{
	typedef VulkanRHIDescriptorSet ConcreteType;
	typedef std::shared_ptr<VulkanRHIDescriptorSet> ConcretePointerType;
};

template<>
struct VulkanResourceTraits<RHIGraphicsPipeline>
{
	typedef VulkanRHIGraphicsPipeline ConcreteType;
	typedef std::shared_ptr<VulkanRHIGraphicsPipeline> ConcretePointerType;
};

template<>
struct VulkanResourceTraits<RHIComputePipeline>
{
	typedef VulkanRHIComputePipeline ConcreteType;
	typedef std::shared_ptr<VulkanRHIComputePipeline> ConcretePointerType;
};

template<>
struct VulkanResourceTraits<RHIRayTracingPipeline>
{
	typedef VulkanRHIRayTracingPipeline ConcreteType;
	typedef std::shared_ptr<VulkanRHIRayTracingPipeline> ConcretePointerType;
};

template<>
struct VulkanResourceTraits<RHIFence>
{
	typedef VulkanRHIFence ConcreteType;
	typedef std::shared_ptr<VulkanRHIFence> ConcretePointerType;
};

template<>
struct VulkanResourceTraits<RHISemaphore>
{
	typedef VulkanRHISemaphore ConcreteType;
	typedef std::shared_ptr<VulkanRHISemaphore> ConcretePointerType;
};


// 类型萃取获得子类
template<typename RHIType>
static inline typename VulkanResourceTraits<RHIType>::ConcreteType* ResourceCast(RHIType* resource)
{
	return static_cast<typename VulkanResourceTraits<RHIType>::ConcreteType*>(resource);
}

template<typename RHIType>
static inline typename VulkanResourceTraits<RHIType>::ConcretePointerType ResourceCast(std::shared_ptr<RHIType> resource)
{
	return static_pointer_cast<typename VulkanResourceTraits<RHIType>::ConcreteType>(resource);
}