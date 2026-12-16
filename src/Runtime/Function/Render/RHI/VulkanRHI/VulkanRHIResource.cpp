#include "VulkanRHIResource.h"
#include "VulkanUtil.h"
#include "VulkanRHI.h"
#include "Function/Render/RHI/RHIResource.h"
#include "Function/Render/RHI/RHIStructs.h"
#include "Core/Log/Log.h"
#include "imgui_impl_vulkan.h"
#include <SDL3/SDL_vulkan.h>
#include <SDL3/SDL.h>
#include "vma.h"

#include <cassert>
#include <cstring>
#include <regex>
#include <spirv_reflect.h>
#include <atomic>
#include <memory>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

//渲染查询 ////////////////////////////////////////////////////////////////////////////////////////////////////////

VulkanRHIRenderQuery::VulkanRHIRenderQuery(const RHIRenderQueryInfo& queryInfo, VulkanRHIBackend& backend)
	: RHIRenderQuery(queryInfo)
{
	device = backend.GetLogicalDevice();

	VkQueryPoolCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
	ci.queryType = VK_QUERY_TYPE_TIMESTAMP;
	ci.queryCount = info.timing_slot_count * info.timing_queue_count * info.timing_queries_per_queue;
	vkCreateQueryPool(device, &ci, nullptr, &pool);
	vkResetQueryPool(device, pool, 0, ci.queryCount);    // 首次写入前查询须处于reset态（否则验证层ERROR触发断点）

	VkPhysicalDeviceProperties props{};
	vkGetPhysicalDeviceProperties(backend.GetPhysicalDevice(), &props);
	periodNs = static_cast<double>(props.limits.timestampPeriod);

	names.assign(ci.queryCount, {});
	used.reset(new std::atomic<uint32_t>[info.timing_slot_count * info.timing_queue_count]());
}

void VulkanRHIRenderQuery::WriteTimestamp(RHICommandListRef command, uint32_t slot, uint32_t queueIndex,uint32_t index, const std::string& passName)
{
	if (!info.enable_gpu_timing) return;
	if (slot >= info.timing_slot_count || queueIndex >= info.timing_queue_count ||
		index >= info.timing_queries_per_queue) return;

	// BOTTOM_OF_PIPE保证时间戳按完成序单调；(槽,队列)子区间内相邻打点差=后一pass的时长。
	// names下标由(队列,流内pass下标)唯一确定——录制worker并发写不同下标安全，无需加锁
	const uint32_t base = SubRangeBase(slot, queueIndex);
	vkCmdWriteTimestamp2(static_cast<VkCommandBuffer>(command->RawHandle()),
		VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, pool, base + index);
	names[base + index] = passName;

	std::atomic<uint32_t>& usedCounter = used[slot * info.timing_queue_count + queueIndex];
	uint32_t cur = usedCounter.load(std::memory_order_relaxed);
	while (index + 1 > cur &&
	       !usedCounter.compare_exchange_weak(cur, index + 1, std::memory_order_relaxed)) {}
}

void VulkanRHIRenderQuery::ResolveFrame(uint32_t slot)
{
	if (!info.enable_gpu_timing || slot >= info.timing_slot_count) return;

	struct Dur { double ms; std::string name; };   // 按值持有——names在打印前清理，指针会悬垂
	std::vector<Dur> durs;
	std::vector<double> queueSpans(info.timing_queue_count, 0.0);   // 各队列首末打点跨度（并发重叠，不可加总）
	// 整链dump素材：按队列保留本帧时间戳与名字（索引序=队列流序）
	std::vector<std::vector<uint64_t>> chainStamps(info.timing_queue_count);
	std::vector<std::vector<std::string>> chainNames(info.timing_queue_count);
	bool anyData = false;

	for (uint32_t q = 0; q < info.timing_queue_count; q++)
	{
		const uint32_t usedIndex = slot * info.timing_queue_count + q;
		const uint32_t count = used[usedIndex].exchange(0, std::memory_order_relaxed);
		if (count == 0) continue;
		anyData = true;

		const uint32_t base = SubRangeBase(slot, q);
		std::vector<uint64_t> stamps(count, 0);
        if (vkGetQueryPoolResults(device, pool, base, count, stamps.size() * sizeof(uint64_t), stamps.data(), sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) != VK_SUCCESS)
        {
            for (uint32_t i = 0; i < count; i++) names[base + i].clear();   // 结果未就绪（理论不可达：fence已过）——丢弃
            continue;
        }
		vkResetQueryPool(device, pool, base, count);    // 复用前重置（hostQueryReset特性）

		chainStamps[q] = stamps;    // names随后清理，链路dump需按值另存
		chainNames[q].assign(count, {});
		for (uint32_t i = 0; i < count; i++) chainNames[q][i] = names[base + i];

		// per-pass执行时长EMA：exec对=ts[2i+1]-ts[2i]（不含等待，
		// 等待由调度器自己建模）。首采样直接采纳，之后alpha=0.25滑动；名字含实例index帧间稳定
		for (uint32_t i = 0; i * 2 + 1 < count; i++)
		{
			const std::string& execName = chainNames[q][i * 2 + 1];
			if (execName.empty()) continue;
			const double execMs = static_cast<double>(stamps[i * 2 + 1] - stamps[i * 2]) * periodNs / 1e6;
			auto& entry = passDurationEMA[execName];
			entry.first = (entry.second == 0) ? execMs : entry.first * 0.75 + execMs * 0.25;
			entry.second++;
		}

		// 时长只在该队列子区间内相邻打点间有效（跨队列时间戳并发交错）
		for (uint32_t i = 1; i < count; i++)
		{
			const std::string& name = names[base + i];
			if (name.empty()) continue;
			durs.push_back({static_cast<double>(stamps[i] - stamps[i - 1]) * periodNs / 1e6, name});
		}
		if (count >= 2)
			queueSpans[q] = static_cast<double>(stamps[count - 1] - stamps[0]) * periodNs / 1e6;

		for (uint32_t i = 0; i < count; i++) names[base + i].clear();   // 本帧重新收集
	}
	if (!anyData) return;

	std::sort(durs.begin(), durs.end(), [](const Dur& a, const Dur& b) { return a.ms > b.ms; });

	resolveCounter++;
	if (resolveCounter <= 2 || resolveCounter % 30 == 0)    // 节流：前2次+每30次输出1行
	{
		printf("[GpuTiming] frame#%llu", (unsigned long long)resolveCounter);
		for (uint32_t q = 0; q < info.timing_queue_count; q++)
			if (queueSpans[q] > 0.0) printf(" q%u=%.2fms", q, queueSpans[q]);
		printf(" top10:");
		for (uint32_t i = 0; i < durs.size() && i < 10; i++)
			printf(" %s=%.2f", durs[i].name.c_str(), durs[i].ms);
		printf("\n");
	}

	// 整链dump（比top10更稀疏）：双打点按索引序还原每队列pass链
	if (resolveCounter == 2 || resolveCounter % 300 == 0)
	{
		uint64_t gmin = UINT64_MAX, gmax = 0;
		for (uint32_t q = 0; q < info.timing_queue_count; q++)
			if (!chainStamps[q].empty())
			{
				gmin = std::min(gmin, chainStamps[q].front());
				gmax = std::max(gmax, chainStamps[q].back());
			}
		if (gmin == UINT64_MAX) return;
		const double p = periodNs / 1e6;
		printf("[GpuChain] f=%llu window=%.2fms\n", (unsigned long long)resolveCounter,
		       static_cast<double>(gmax - gmin) * p);
		for (uint32_t q = 0; q < info.timing_queue_count; q++)
		{
			const std::vector<uint64_t>& ts = chainStamps[q];
			const std::vector<std::string>& nm = chainNames[q];
			if (ts.empty()) continue;
			printf("[GpuChain] f=%llu q%u span=%.2fms t0=+%.2fms passes=%zu\n", (unsigned long long)resolveCounter, q,
			       static_cast<double>(ts.back() - ts.front()) * p, static_cast<double>(ts.front() - gmin) * p, ts.size() / 2);
			for (uint32_t i = 0; i * 2 + 1 < ts.size(); i++)
			{
				if (nm[i * 2 + 1].empty()) continue;
				if (i == 0)
					printf("[GpuChain] %llu q%u #%02d %-30s w=     -- e=%6.2f t=%7.2f\n", (unsigned long long)resolveCounter, q, i,
					       nm[i * 2 + 1].c_str(), static_cast<double>(ts[1] - ts[0]) * p,
					       static_cast<double>(ts[0] - gmin) * p);
				else
					printf("[GpuChain] %llu q%u #%02d %-30s w=%6.2f e=%6.2f t=%7.2f\n", (unsigned long long)resolveCounter, q, i,
					       nm[i * 2 + 1].c_str(), static_cast<double>(ts[i * 2] - ts[i * 2 - 1]) * p,
					       static_cast<double>(ts[i * 2 + 1] - ts[i * 2]) * p, static_cast<double>(ts[i * 2] - gmin) * p);
			}
		}
	}
}

double VulkanRHIRenderQuery::GetPassDurationMs(const std::string& passName, double fallbackMs) const
{
	auto found = passDurationEMA.find(passName);
	if (found == passDurationEMA.end() || found->second.second < 3) return fallbackMs;   // 采样<3帧视为冷启动噪声（首帧冷数据百ms级假象），调度权重不可信
	return found->second.first;
}

void VulkanRHIRenderQuery::Destroy()
{
	if (pool != VK_NULL_HANDLE)
	{
		vkDestroyQueryPool(device, pool, nullptr);
		pool = VK_NULL_HANDLE;
	}
}

RHIRenderQueryRef VulkanRHIBackend::CreateRenderQuery(const RHIRenderQueryInfo& info)
{
	RHIRenderQueryRef query = std::make_shared<VulkanRHIRenderQuery>(info, *this);
	RegisterResource(query);

	return query;
}

//基本资源 ////////////////////////////////////////////////////////////////////////////////////////////////////////

// 队列是被动句柄：提交原语已迁至命令线路（VulkanRHICommandContext::Submit，
// 由RHICommandList门面经载体context调用），队列仅在彼处被读取句柄与队列族

VulkanRHISurface::VulkanRHISurface(SDL_Window* window, VulkanRHIBackend& backend)
    :RHISurface()
{
    int width, height;
    SDL_GetWindowSize(window, &width, &height);
    extent = { (uint32_t)width, (uint32_t)height };

    if (!SDL_Vulkan_CreateSurface(window, backend.GetInstance(), nullptr, &handle))
    {
        LOG_FATAL("Failed to create window surface!");
    }
}

void VulkanRHISurface::Destroy() 
{ 
    vkDestroySurfaceKHR(Backend()->GetInstance(), handle, nullptr); 
} 

VulkanRHISwapchain::VulkanRHISwapchain(const RHISwapchainInfo& info, VulkanRHIBackend& backend)
: RHISwapchain(info)
{
    VkPhysicalDevice device = backend.GetPhysicalDevice();
    VkDevice logicalDevice = backend.GetLogicalDevice();
    VkSurfaceKHR surface = ResourceCast(info.surface)->GetHandle();

    // 设备支持信息
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(device, surface, &capabilities);

    uint32_t size;
    vkGetPhysicalDeviceSurfaceFormatsKHR(device, surface, &size, nullptr);
    availableFormats.resize(size);
    vkGetPhysicalDeviceSurfaceFormatsKHR(device, surface, &size, availableFormats.data());

    vkGetPhysicalDeviceSurfacePresentModesKHR(device, surface, &size, nullptr);
    availablePresentModes.resize(size);
    vkGetPhysicalDeviceSurfacePresentModesKHR(device, surface, &size, availablePresentModes.data());

    // 交换链基本信息
    VkSurfaceFormatKHR surfaceFormat = ChooseSwapSurfaceFormat(VulkanUtil::RHIFormatToVkFormat(info.format));
    RHIFormat targetFormat = VulkanUtil::VkFormatToRHIFormat(surfaceFormat.format);
    if(targetFormat != info.format)
    {
        this->info.format = targetFormat;
        LOG_FATAL("Cant find swapchain image format support!");
    }

    VkPresentModeKHR presentMode = ChooseSwapPresentMode();

    VkExtent2D extent = ChooseSwapExtent();
    if(extent.width != info.extent.width || extent.height != info.extent.height) 
    {
        this->info.extent = { extent.width, extent.height };
        LOG_FATAL("Cant find suitable swapchain image extent!");
    }

    // 交换链图像数目
    uint32_t imageCount = std::max(info.imageCount, capabilities.minImageCount);
    if (capabilities.maxImageCount > 0 && imageCount > capabilities.maxImageCount) 
    {
        imageCount = capabilities.maxImageCount;
    }
    if(info.imageCount != imageCount) 
    {
        this->info.imageCount = capabilities.maxImageCount;
        LOG_DEBUG("Swapchain image count is greater than capability maximum!");
    }

    // 创建交换链信息
    VkSwapchainCreateInfoKHR createInfo = {};
    createInfo.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    createInfo.surface = surface;
    createInfo.minImageCount = imageCount;
    createInfo.imageFormat = surfaceFormat.format;
    createInfo.imageColorSpace = surfaceFormat.colorSpace;
    createInfo.imageExtent = extent;
    createInfo.imageArrayLayers = 1;
    createInfo.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | 
                            VK_IMAGE_USAGE_TRANSFER_SRC_BIT | 
                            VK_IMAGE_USAGE_TRANSFER_DST_BIT | 
                            VK_IMAGE_USAGE_SAMPLED_BIT | 
                            VK_IMAGE_USAGE_STORAGE_BIT;

    // 检测队列族对交换链图像的操作方式
    /*
    uint32_t queueFamilyIndices[] = { (uint32_t)queueInfo.graphicsFamily, (uint32_t)queueInfo.presentFamily };
    if (queueInfo.graphicsFamily != queueInfo.presentFamily) {
        createInfo.imageSharingMode = VK_SHARING_MODE_CONCURRENT;   // 图像可被多个队列族访问
        createInfo.queueFamilyIndexCount = 2;
        createInfo.pQueueFamilyIndices = queueFamilyIndices;
    }
    else {
        createInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;    // 图像同一时间只能被单个队列族访问
        createInfo.queueFamilyIndexCount = 0; // Optional
        createInfo.pQueueFamilyIndices = nullptr; // Optional
    }
    */
    createInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;    // 图像同一时间只能被单个队列族访问
    createInfo.queueFamilyIndexCount = 0; // Optional
    createInfo.pQueueFamilyIndices = nullptr; // Optional

    createInfo.preTransform = capabilities.currentTransform;                    // 变换操作，例如旋转反转，用默认
    createInfo.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;              // 透明度混合
    createInfo.presentMode = presentMode;                                       // 刷新模式
    createInfo.clipped = VK_TRUE;                                               // 裁剪（遮挡或再可视范围外等）
    createInfo.oldSwapchain = VK_NULL_HANDLE;                                   // 交换链更新时使用

    if (vkCreateSwapchainKHR(logicalDevice, &createInfo, nullptr, &handle) != VK_SUCCESS)
    {
        LOG_FATAL("Failed to create swap chain!");
    }

    vkGetSwapchainImagesKHR(logicalDevice, handle, &imageCount, nullptr);   // 获取image句柄
    images.resize(imageCount);
    vkGetSwapchainImagesKHR(logicalDevice, handle, &imageCount, images.data());

    imageFormat = surfaceFormat.format;  // 存储extent和format
    imageExtent = extent;

    for(uint32_t i = 0; i < imageCount; i++)
    {
        RHITextureInfo info = {
            .format = targetFormat,
            .extent = { extent.width, extent.height, 1},
            .arrayLayers = 1,
            .mipLevels = 1,
            .memoryUsage = MEMORY_USAGE_GPU_ONLY,
            .type = RESOURCE_TYPE_TEXTURE | RESOURCE_TYPE_RENDER_TARGET,
            .creationFlag = TEXTURE_CREATION_NONE
        };

        RHITextureRef texture = std::make_shared<VulkanRHITexture>(info, backend, images[i]);
        textures.push_back(texture);

        // 留着RESOURCE_STATE_UNDEFINED之后处理其实也可以，可加可不加
        backend.GetImmediateCommand()->TextureBarrier(
            {texture, RESOURCE_STATE_UNDEFINED, RESOURCE_STATE_PRESENT, {TEXTURE_ASPECT_COLOR, 0, 1, 0, 1}});
        backend.GetImmediateCommand()->Flush();
    }
}

RHITextureRef VulkanRHISwapchain::GetNewFrame(RHIFenceRef fence, RHISemaphoreRef signalSemaphore) 
{
    VkFence signalFence = VK_NULL_HANDLE;
    VkSemaphore semaphore = VK_NULL_HANDLE;

    if(fence != nullptr) signalFence = ResourceCast(fence)->GetHandle();
    if(signalSemaphore != nullptr) semaphore = ResourceCast(signalSemaphore)->GetHandle();

	VkResult result = vkAcquireNextImageKHR(Backend()->GetLogicalDevice(),      //TODO 窗口变化
    handle, UINT64_MAX, semaphore, signalFence, &currentIndex);

    return textures[currentIndex];
}

void VulkanRHISwapchain::Present(RHISemaphoreRef waitSemaphore)
{
    VkSemaphore semaphore = VK_NULL_HANDLE;
    if(waitSemaphore != nullptr) semaphore = ResourceCast(waitSemaphore)->GetHandle();

    VkPresentInfoKHR presentInfo{};
    presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    presentInfo.swapchainCount = 1;
    presentInfo.pSwapchains = &handle;
    presentInfo.pImageIndices = &currentIndex;
    presentInfo.pResults = nullptr;
    presentInfo.waitSemaphoreCount = semaphore == VK_NULL_HANDLE ? 0 : 1;
    presentInfo.pWaitSemaphores = &semaphore;

    if (vkQueuePresentKHR(ResourceCast(info.presentQueue)->GetHandle(), &presentInfo) != VK_SUCCESS) 
    {
        LOG_FATAL("Failed to present swap chain image!\n");
    }
}

VkSurfaceFormatKHR VulkanRHISwapchain::ChooseSwapSurfaceFormat(VkFormat targetFormat) 
{
    // 选择通道标准，以及色彩空间
    std::cout << "Available swapchain surface formats:" << std::endl;
    for (const auto format : availableFormats) {
        std::cout << format.format << " : " << format.colorSpace << std::endl;
    }
    std::cout << " " << std::endl;

    if (availableFormats.size() == 1 && availableFormats[0].format == VK_FORMAT_UNDEFINED) {    //无偏向性，任选
        return { VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR };
    }

    for (const auto& availableFormat : availableFormats) {
        if (availableFormat.format == targetFormat && availableFormat.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            return availableFormat;
        }
    }

    return availableFormats[0];
}

VkPresentModeKHR VulkanRHISwapchain::ChooseSwapPresentMode() 
{
    // 选择刷新模式
    std::cout << "Available swapchain present modes:" << std::endl;
    for (const auto mode : availablePresentModes) {
        std::cout << mode << std::endl;
    }
    std::cout << " " << std::endl;

    VkPresentModeKHR bestMode;
    bestMode = VK_PRESENT_MODE_IMMEDIATE_KHR;         // normal
    //bestMode = VK_PRESENT_MODE_MAILBOX_KHR;             // low latency
    //bestMode = VK_PRESENT_MODE_FIFO_RELAXED_KHR;      // minimize stuttering
    //bestMode = VK_PRESENT_MODE_FIFO_KHR;              // low power consumption
    
    // for (const auto& availablePresentMode : presentModes) {
    //     if (availablePresentMode == VK_PRESENT_MODE_MAILBOX_KHR) {
    //         return availablePresentMode;
    //     }
    //     else if (availablePresentMode == VK_PRESENT_MODE_IMMEDIATE_KHR) {
    //         bestMode = availablePresentMode;
    //     }
    // }

    return bestMode;
}

VkExtent2D VulkanRHISwapchain::ChooseSwapExtent() 
{
    // 选择分辨率
    std::cout << "Swapchain extent: " << capabilities.currentExtent.width << " : " << capabilities.currentExtent.height << std::endl;

    if (capabilities.currentExtent.width != std::numeric_limits<uint32_t>::max()) 
    {
        return capabilities.currentExtent;
    }
    else {
        //int width, height;
        //glfwGetWindowSize(pWindow, &width, &height);
        VkExtent2D actualExtent = { info.extent.width, info.extent.height };

        //std::cout << width << " " << height << std::endl;

        actualExtent.width = std::max(capabilities.minImageExtent.width, std::min(capabilities.maxImageExtent.width, actualExtent.width));
        actualExtent.height = std::max(capabilities.minImageExtent.height, std::min(capabilities.maxImageExtent.height, actualExtent.height));

        return actualExtent;
    }
}

void VulkanRHISwapchain::Destroy() 
{ 
    vkDestroySwapchainKHR(Backend()->GetLogicalDevice(), handle, nullptr); 
} 

VulkanRHICommandPool::VulkanRHICommandPool(const RHICommandPoolInfo& info, VulkanRHIBackend& backend)
: RHICommandPool(info)
{
    VkCommandPoolCreateInfo poolInfo = {};
    poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    poolInfo.queueFamilyIndex = ResourceCast(info.queue)->GetQueueFamilyIndex();  //命令池需要绑定队列族，使用其指定的命令类型
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT; // Optional

    if (vkCreateCommandPool(backend.GetLogicalDevice(), &poolInfo, nullptr, &handle) != VK_SUCCESS) 
    {
        LOG_FATAL("Failed to create command pool!");
    }
}

void VulkanRHICommandPool::Destroy()
{
    vkDestroyCommandPool(Backend()->GetLogicalDevice(), handle, nullptr);
}

//缓冲，纹理，着色器，加速结构 ////////////////////////////////////////////////////////////////////////////////////////////////////////

VulkanRHIBuffer::VulkanRHIBuffer(const RHIBufferInfo& info, VulkanRHIBackend& backend)
: RHIBuffer(info)
{
    VkBufferUsageFlags usage = VulkanUtil::ResourceTypeToBufferUsage(info.type);
    if (info.memoryUsage == MEMORY_USAGE_GPU_ONLY || info.memoryUsage == MEMORY_USAGE_GPU_TO_CPU)   usage |= VK_BUFFER_USAGE_TRANSFER_DST_BIT;

    VkBufferCreateInfo bufferInfo = {};
    bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufferInfo.size = info.size;
    bufferInfo.usage = usage;
    bufferInfo.sharingMode = VulkanUtil::ResourceSharingModeToSharingMode(info.sharingMode);
    bufferInfo.queueFamilyIndexCount = 0,
    bufferInfo.pQueueFamilyIndices = NULL;

    // CONCURRENT 资源的族集（与image侧同规则；EXCLUSIVE保持0/NULL）
    uint32_t bufferConcurrentFamilies[QUEUE_TYPE_MAX_ENUM];
    if (bufferInfo.sharingMode == VK_SHARING_MODE_CONCURRENT)
    {
        assert(info.concurrentFamilyCount > 0);

        for (int i = 0; i < info.concurrentFamilyCount; i++)
            bufferConcurrentFamilies[i] = backend.GetQueueFamilyIndexOf((QueueType)info.concurrentFamilies[i]);

        bufferInfo.queueFamilyIndexCount = info.concurrentFamilyCount;
        bufferInfo.pQueueFamilyIndices = bufferConcurrentFamilies;
    }

    VmaAllocationCreateInfo allocationCreateInfo = {};
    allocationCreateInfo.usage = VulkanUtil::MemoryUsageToVma(info.memoryUsage);
    if(info.creationFlag & BUFFER_CREATION_PERSISTENT_MAP) 
    {
        allocationCreateInfo.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT;
        mapped = true;
    }
    //allocationCreateInfo.requiredFlags    //必要需求
    //allocationCreateInfo.preferredFlags   //尽量满足的需求

    //VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT 强制要求单独开辟内存
    //VMA_ALLOCATION_CREATE_MAPPED_BIT  强制持久映射，可由allocationInfo.pMappedData直接访问
    //vmaFlushAllocation(), vmaInvalidateAllocation() 指定缓存写入和缓存失效

    allocationInfo = {};
    if(info.creationFlag & BUFFER_CREATION_FORCE_ALIGNMENT)
    {
        // 带上一个256位对齐，光追等会用到
        if(vmaCreateBufferWithAlignment(backend.GetMemoryAllocator(), 
                &bufferInfo, 
                &allocationCreateInfo, 
                256, 
                &handle, 
                &allocation, 
                &allocationInfo) != VK_SUCCESS)
        {
            LOG_FATAL("VMA failed to allocate buffer!");
        }
    }
    else 
    {
        if(vmaCreateBuffer(backend.GetMemoryAllocator(), 
                &bufferInfo, 
                &allocationCreateInfo, 
                &handle, 
                &allocation, 
                &allocationInfo) != VK_SUCCESS)
        {
            LOG_FATAL("VMA failed to allocate buffer!");
        }
    }
    
    //vmaMapMemory(VmaAllocator  _Nonnull allocator, VmaAllocation  _Nonnull allocation, void * _Nullable * _Nonnull ppData)
    {
        char autoName[96];
        if(info.size >= 1024ull * 1024)
            snprintf(autoName, sizeof(autoName), "Buf_%uMB_%s_%s%s", (uint32_t)(info.size / (1024ull * 1024)),
                VulkanUtil::MemoryUsageToTag(info.memoryUsage), VulkanUtil::ResourceTypeToTag(info.type).c_str(),
                (info.creationFlag & BUFFER_CREATION_PERSISTENT_MAP) ? "_PM" : "");
        else
            snprintf(autoName, sizeof(autoName), "Buf_%uKB_%s_%s%s", (uint32_t)(info.size / 1024),
                VulkanUtil::MemoryUsageToTag(info.memoryUsage), VulkanUtil::ResourceTypeToTag(info.type).c_str(),
                (info.creationFlag & BUFFER_CREATION_PERSISTENT_MAP) ? "_PM" : "");
        VulkanUtil::SetDebugObjectName(backend.GetLogicalDevice(), VK_OBJECT_TYPE_BUFFER, (uint64_t)(uintptr_t)handle, autoName);
    }
}

uint64_t VulkanRHIBuffer::GetAddress() const
{
    return VulkanUtil::GetBufferDeviceAddress(handle, Backend()->GetLogicalDevice());
}

void VulkanRHIBuffer::SetDebugName(const std::string& name)
{
    VulkanUtil::SetDebugObjectName(Backend()->GetLogicalDevice(), VK_OBJECT_TYPE_BUFFER, (uint64_t)(uintptr_t)handle, name.c_str());
}

void* VulkanRHIBuffer::Map()
{
    if(info.creationFlag & BUFFER_CREATION_PERSISTENT_MAP) return allocationInfo.pMappedData;
    if(!mapped) 
    {
        vmaMapMemory(Backend()->GetMemoryAllocator(), allocation, &pointer);
        mapped = true;
    }
    return pointer;
}

void VulkanRHIBuffer::UnMap()
{
    if(mapped && !(info.creationFlag & BUFFER_CREATION_PERSISTENT_MAP))
    {
        vmaUnmapMemory(Backend()->GetMemoryAllocator(), allocation);
        pointer = nullptr;
        mapped = false;
    }
}

// void VulkanRHIBuffer::FlushRange(uint32_t size, uint32_t offset)
// {
//     uint32_t realSize = (size == 0) ? info.size - offset : size;
//     //vkFlushMappedMemoryRanges()
//     vmaFlushAllocation(Backend()->GetMemoryAllocator(), allocation, offset, realSize);
// }

void VulkanRHIBuffer::Destroy()
{
    if(mapped && !(info.creationFlag & BUFFER_CREATION_PERSISTENT_MAP))
    {
        vmaUnmapMemory(Backend()->GetMemoryAllocator(), allocation);
        pointer = nullptr;
        mapped = false;
    }
    vmaDestroyBuffer(Backend()->GetMemoryAllocator(), handle, allocation);
}

VulkanRHITexture::VulkanRHITexture(const RHITextureInfo& info, VulkanRHIBackend& backend, VkImage image)
: RHITexture(info)
{
    TextureAspectFlags aspects =    IsDepthStencilFormat(info.format) ? TEXTURE_ASPECT_DEPTH_STENCIL :
                                    IsDepthFormat(info.format) ? TEXTURE_ASPECT_DEPTH :
                                    IsStencilFormat(info.format) ? TEXTURE_ASPECT_STENCIL : TEXTURE_ASPECT_COLOR;
    defaultRange = {aspects, 0, info.mipLevels, 0, info.arrayLayers};
    defaultLayers = {aspects, 0, 0, info.arrayLayers};

    if(image != VK_NULL_HANDLE)     // 留给swapchain的初始化方式
    {
        handle = image; 
        return;
    }

    VkFormat format = VulkanUtil::RHIFormatToVkFormat(info.format);

    VkImageUsageFlags usage = VulkanUtil::ResourceTypeToImageUsage(info.type);
    if(IsDepthFormat(info.format) || IsStencilFormat(info.format))   usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    else if(info.type & RESOURCE_TYPE_RENDER_TARGET)                                usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    

    VkImageType type =  info.extent.depth > 1 ? VK_IMAGE_TYPE_3D :
                        info.extent.height > 1 ? VK_IMAGE_TYPE_2D : 
                        VK_IMAGE_TYPE_1D;
    if(info.creationFlag & TEXTURE_CREATION_FORCE_2D) type = VK_IMAGE_TYPE_2D;
    if(info.creationFlag & TEXTURE_CREATION_FORCE_3D) type = VK_IMAGE_TYPE_3D;

    VkImageCreateFlags flag = 0;
    if(info.type & RESOURCE_TYPE_TEXTURE_CUBE)      flag |= VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
    if(type == VK_IMAGE_TYPE_3D)                    flag |= VK_IMAGE_CREATE_2D_ARRAY_COMPATIBLE_BIT_KHR;


    VkImageCreateInfo imageInfo = {};
    imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.imageType = type;
    imageInfo.extent.width = info.extent.width;
    imageInfo.extent.height = info.extent.height;
    imageInfo.extent.depth = info.extent.depth;
    imageInfo.mipLevels = info.mipLevels;
    imageInfo.arrayLayers = info.arrayLayers;   
    if(info.type & RESOURCE_TYPE_TEXTURE_CUBE) imageInfo.arrayLayers = std::max(imageInfo.arrayLayers, (uint32_t)6);
    imageInfo.format = format;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.usage = usage;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    imageInfo.sharingMode = VulkanUtil::ResourceSharingModeToSharingMode(info.sharingMode);
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.flags = flag; // Optional

    uint32_t concurrentFamilies[QUEUE_TYPE_MAX_ENUM];
    if (imageInfo.sharingMode == VK_SHARING_MODE_CONCURRENT)
    {
        assert(info.concurrentFamilyCount > 0);

        for (int i = 0; i < info.concurrentFamilyCount; i++)
        {
            concurrentFamilies[i] = backend.GetQueueFamilyIndexOf((QueueType)info.concurrentFamilies[i]);
        }
        imageInfo.queueFamilyIndexCount = info.concurrentFamilyCount;
        imageInfo.pQueueFamilyIndices = concurrentFamilies;
    }

    VmaAllocationCreateInfo allocationCreateInfo = {};
    allocationCreateInfo.usage = VulkanUtil::MemoryUsageToVma(info.memoryUsage);

    allocationInfo = {};
    if(vmaCreateImage(backend.GetMemoryAllocator(), &imageInfo, &allocationCreateInfo, &handle, &allocation, &allocationInfo) != VK_SUCCESS)
    {
        LOG_FATAL("VMA failed to allocate image!");
    }

    {
        char autoName[96];
        snprintf(autoName, sizeof(autoName), "Tex_%ux%ux%u_L%u_M%u_F%d",
                    imageInfo.extent.width, imageInfo.extent.height, imageInfo.extent.depth,
                    imageInfo.arrayLayers, imageInfo.mipLevels, (int)info.format);
        VulkanUtil::SetDebugObjectName(backend.GetLogicalDevice(), VK_OBJECT_TYPE_IMAGE,
            (uint64_t)(uintptr_t)handle, autoName);
    }
}

void VulkanRHITexture::SetDebugName(const std::string& name)
{
    VulkanUtil::SetDebugObjectName(Backend()->GetLogicalDevice(), VK_OBJECT_TYPE_IMAGE, (uint64_t)(uintptr_t)handle, name.c_str());
}

void VulkanRHITexture::Destroy()
{
    vmaDestroyImage(Backend()->GetMemoryAllocator(), handle, allocation);
}

VulkanRHITextureView::VulkanRHITextureView(const RHITextureViewInfo& info, VulkanRHIBackend& backend)
: RHITextureView(info)
{
    //bindless/材质等非RDG路径，{}=合法"整纹理view"声明语义；RDG边路径已在PassInfoAnalysis展开具体值，不再走到本兜底
    if(info.subresource.aspect == TEXTURE_ASPECT_NONE)  this->info.subresource = info.texture->GetDefaultSubresourceRange();

    if((info.viewType == VIEW_TYPE_1D || info.viewType == VIEW_TYPE_2D || info.viewType == VIEW_TYPE_3D) &&
        this->info.subresource.layerCount > 1)
        LOG_DEBUG("[RHITextureView] WARNING: single-layer viewType(%d) with layerCount(%d) layers=%d mips=%d",
                    (int)info.viewType, (int)this->info.subresource.layerCount,
                    (int)this->info.subresource.baseArrayLayer, (int)this->info.subresource.levelCount);

    RHITextureInfo textureInfo = ResourceCast(info.texture)->GetInfo();
    VkImageAspectFlags aspectMask = VulkanUtil::TextureAspectToVk(this->info.subresource.aspect);

    // if(IsDepthStencilFormat(info.format)) 
    // {
    //     aspectMask |= VK_IMAGE_ASPECT_DEPTH_BIT;
    //     if(IsStencilFormat(info.format))        aspectMask |= VK_IMAGE_ASPECT_STENCIL_BIT;
    // }
    // else 
    // {
    //     if(textureInfo.type & RESOURCE_TYPE_TEXTURE)    aspectMask |= VK_IMAGE_ASPECT_COLOR_BIT;
    //     if(textureInfo.type & RESOURCE_TYPE_RW_TEXTURE) aspectMask |= VK_IMAGE_ASPECT_COLOR_BIT;
    // }

    VkImageViewCreateInfo viewInfo = {};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = ResourceCast(info.texture)->GetHandle();
    viewInfo.viewType = VulkanUtil::TextureViewTypeToVk(info.viewType);  
    viewInfo.format = VulkanUtil::RHIFormatToVkFormat(info.format);                  
    viewInfo.components.r = VK_COMPONENT_SWIZZLE_IDENTITY;    
    viewInfo.components.g = VK_COMPONENT_SWIZZLE_IDENTITY;
    viewInfo.components.b = VK_COMPONENT_SWIZZLE_IDENTITY;
    viewInfo.components.a = VK_COMPONENT_SWIZZLE_IDENTITY;
    viewInfo.subresourceRange.aspectMask = aspectMask;
    viewInfo.subresourceRange.baseArrayLayer = this->info.subresource.baseArrayLayer;
    viewInfo.subresourceRange.baseMipLevel = this->info.subresource.baseMipLevel;
    viewInfo.subresourceRange.layerCount = this->info.subresource.layerCount;
    viewInfo.subresourceRange.levelCount = this->info.subresource.levelCount;

    if (vkCreateImageView(backend.GetLogicalDevice(), &viewInfo, nullptr, &handle) != VK_SUCCESS) 
    {
        LOG_FATAL("Failed to create texture image view!");
    }
}

void VulkanRHITextureView::Destroy()
{
    vkDestroyImageView(Backend()->GetLogicalDevice(), handle, nullptr);
}

VulkanRHISampler::VulkanRHISampler(const RHISamplerInfo& info, VulkanRHIBackend& backend)
: RHISampler(info)
{
    VkSamplerCreateInfo samplerInfo = {};
    samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    samplerInfo.magFilter = VulkanUtil::FilterTypeToVk(info.magFilter);   //放大滤波  //LOD较小（较近）时使用？？
    samplerInfo.minFilter = VulkanUtil::FilterTypeToVk(info.minFilter);   //缩小滤波
    samplerInfo.mipmapMode = VulkanUtil::MipMapModeToVk(info.mipmapMode);
    samplerInfo.anisotropyEnable = info.maxAnisotropy > 0.0f ? VK_TRUE : VK_FALSE;
    samplerInfo.maxAnisotropy = info.maxAnisotropy;
    samplerInfo.minLod = 0.0f;                           
    samplerInfo.maxLod = 100.0f;
    samplerInfo.mipLodBias = info.mipLodBias;              
    samplerInfo.addressModeU = VulkanUtil::AddressModeToVk(info.addressModeU);
    samplerInfo.addressModeV = VulkanUtil::AddressModeToVk(info.addressModeV);
    samplerInfo.addressModeW = VulkanUtil::AddressModeToVk(info.addressModeW);
    samplerInfo.borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
    samplerInfo.compareEnable = info.compareFunction == COMPARE_FUNCTION_NEVER ? VK_FALSE : VK_TRUE;
    samplerInfo.compareOp = VulkanUtil::CompareFunctionToVk(info.compareFunction);

    // VkPhysicalDeviceProperties properties{};
    // vkGetPhysicalDeviceProperties(Backend::Get()->physicalDevice, &properties);
    // samplerInfo.maxAnisotropy = properties.limits.maxSamplerAnisotropy; //设备支持的最大各向异性滤波采样数目
    // if (maxAnisotropy > 0)
    // {
    //     samplerInfo.anisotropyEnable = VK_TRUE;             //各向异性滤波
    //     samplerInfo.maxAnisotropy = (float)maxAnisotropy;   //设备支持的最大各向异性滤波采样数目
    // }
    // else
    // {
    //     samplerInfo.anisotropyEnable = VK_FALSE;
    // }

    //add a extension struct to enable Min mode
    VkSamplerReductionModeCreateInfoEXT createInfoReduction = {};
    createInfoReduction.sType = VK_STRUCTURE_TYPE_SAMPLER_REDUCTION_MODE_CREATE_INFO_EXT;
    createInfoReduction.reductionMode = VulkanUtil::SamplerReductionModeToVk(info.reductionMode);
    samplerInfo.pNext = &createInfoReduction;

    if (vkCreateSampler(backend.GetLogicalDevice(), &samplerInfo, nullptr, &handle) != VK_SUCCESS) 
    {
        LOG_FATAL("Failed to create texture sampler!");
    }
}

void VulkanRHISampler::Destroy()
{
    vkDestroySampler(Backend()->GetLogicalDevice(), handle, nullptr);
}

VulkanRHIShader::VulkanRHIShader(const RHIShaderInfo& info, VulkanRHIBackend& backend)
: RHIShader(info)
{
    // 从spv文件的字符串信息里收集定义的宏
    std::regex pattern("#define (\\w+)");
    for (std::cregex_iterator it((char*)info.code.data(), (char*)info.code.data() + info.code.size(), pattern); 
            it != std::cregex_iterator{}; it++) 
    {
        reflectInfo.definedSymbols.insert((*it)[1].str());
    }

    // 创建ShaderModule
    VkShaderModuleCreateInfo createInfo = {};
    createInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    createInfo.codeSize = info.code.size();
    createInfo.pCode = (const uint32_t*)info.code.data();

    if (vkCreateShaderModule(backend.GetLogicalDevice(), &createInfo, nullptr, &handle) != VK_SUCCESS) 
    {
        LOG_FATAL("Failed to create shader module!");
    }
    this->info.code.clear();    // 代码不需要带着了

    // 收集反射信息
    SpvReflectShaderModule module;
    SpvReflectResult result = spvReflectCreateShaderModule(info.code.size(), info.code.data(), &module);
    if(result != SPV_REFLECT_RESULT_SUCCESS)    LOG_DEBUG("Failed to generate shader reflect data!");
    if(module.entry_point_count != 1)           LOG_DEBUG("Shader file contains more than one entry!");   //暂时只做单entry吧       

    const SpvReflectEntryPoint* entry = spvReflectGetEntryPoint(&module, module.entry_points[0].name);

    reflectInfo.name = std::string(entry->name);
    reflectInfo.frequency = VulkanUtil::SpvShaderStageToFrequency(entry->shader_stage);
    if (reflectInfo.frequency == SHADER_FREQUENCY_COMPUTE)
    {
        reflectInfo.localSizeX = entry->local_size.x;
        reflectInfo.localSizeY = entry->local_size.y;
        reflectInfo.localSizeZ = entry->local_size.z;
    }

    // bool isGLSL = module.source_language & SpvSourceLanguageGLSL;
    // bool isHLSL = module.source_language & SpvSourceLanguageHLSL;

    // pushConstant使用信息（VulkanUtil::ValidatePipelineBindings用：校验RS的PC range是否覆盖使用它的stage与大小）
    uint32_t pushConstantCnt = 0;
    spvReflectEnumeratePushConstantBlocks(&module, &pushConstantCnt, NULL);
    if (pushConstantCnt > 0)
    {
        std::vector<SpvReflectBlockVariable*> blockVariables(pushConstantCnt);
        spvReflectEnumeratePushConstantBlocks(&module, &pushConstantCnt, blockVariables.data());
        reflectInfo.usePushConstant = true;
        for(uint32_t i = 0; i < pushConstantCnt; i++)
            reflectInfo.pushConstantSize = std::max(reflectInfo.pushConstantSize, blockVariables[i]->size);
    }

    // 着色器输入和输出
    uint32_t inputVariableCnt;
    spvReflectEnumerateInputVariables(&module, &inputVariableCnt, NULL);
    if (inputVariableCnt > 0)
    {
        std::vector<SpvReflectInterfaceVariable*> inputVariables(inputVariableCnt);   
        spvReflectEnumerateInputVariables(&module, &inputVariableCnt, inputVariables.data()); 

        for(uint32_t i = 0; i < inputVariableCnt; i++)
        {
            if(inputVariables[i]->location < MAX_SHADER_IN_OUT_VARIABLES)
                reflectInfo.inputVariables[inputVariables[i]->location] = VulkanUtil::SpvFormatToRHIFormat(inputVariables[i]->format);
        }
    }

    uint32_t outputVariableCnt;
    spvReflectEnumerateOutputVariables(&module, &outputVariableCnt, NULL);
    if(outputVariableCnt > 0)
    {
        std::vector<SpvReflectInterfaceVariable*> outputVariables(outputVariableCnt);
        spvReflectEnumerateOutputVariables(&module, &outputVariableCnt, outputVariables.data());

        for(uint32_t i = 0; i < outputVariableCnt; i++)
        {
            if(outputVariables[i]->location < MAX_SHADER_IN_OUT_VARIABLES)
                reflectInfo.outputVariables[outputVariables[i]->location] = VulkanUtil::SpvFormatToRHIFormat(outputVariables[i]->format);
        }
    }

    // specialization constant
    // uint32_t specializationConstantCnt;
    // spvReflectEnumerateSpecializationConstants(&module, &specializationConstantCnt, NULL);
    // if(specializationConstantCnt > 0)
    // {
    //     std::vector<SpvReflectSpecializationConstant*> specializationConstants(specializationConstantCnt);
    //     spvReflectEnumerateSpecializationConstants(&module, &specializationConstantCnt, specializationConstants.data());

    //     for(uint32_t i = 0; i < specializationConstantCnt; i++)
    //     {
    //         specializationConstants[i];
    //     }       
    // }

    // interface variable
    // uint32_t interfaceVariableCnt;
    // spvReflectEnumerateInterfaceVariables(&module, &interfaceVariableCnt, NULL);
    // if(interfaceVariableCnt > 0)
    // {
    //     std::vector<SpvReflectInterfaceVariable*> interfaceVariables(interfaceVariableCnt);
    //     spvReflectEnumerateInterfaceVariables(&module, &interfaceVariableCnt, interfaceVariables.data());

    //     for(uint32_t i = 0; i < interfaceVariableCnt; i++)
    //     {
    //         interfaceVariables[i];
    //     }       
    // }


    // 描述符
    uint32_t descriptorSetCnt;
    spvReflectEnumerateDescriptorSets(&module, &descriptorSetCnt, NULL);
    if (descriptorSetCnt > 0)
    {
        std::vector<SpvReflectDescriptorSet*> descriptorSets(descriptorSetCnt);
        spvReflectEnumerateDescriptorSets(&module, &descriptorSetCnt, descriptorSets.data());
        
        uint32_t descriptorSize = 0;
        for (uint32_t i = 0; i < descriptorSetCnt; i++)   descriptorSize += descriptorSets[i]->binding_count;
        reflectInfo.resources.resize(descriptorSize);

        uint32_t i = 0;
        for (uint32_t set = 0; set < descriptorSetCnt; set++)
        {
            SpvReflectDescriptorSet* currentSet = descriptorSets[set];

            for (uint32_t binding = 0; binding < currentSet->binding_count; binding++, i++)
            {
                SpvReflectDescriptorBinding* currentBinding = currentSet->bindings[binding];

                ShaderResourceEntry& entry = reflectInfo.resources[i];
                //entry.name = std::string(currentBinding->name);
                entry.set = currentBinding->set;
                entry.binding = currentBinding->binding; 
                entry.size = currentBinding->count;
                entry.type = VulkanUtil::SpvDescriptorTypeToResourceType(currentBinding->descriptor_type);
                entry.frequency = reflectInfo.frequency;
                entry.used = currentBinding->accessed != 0;   // 静态使用分析：声明未使用的绑定（如共享include带来的）无需RS后备

                if (entry.set == 2 && !entry.used)

                if ((currentBinding->type_description->type_flags & SPV_REFLECT_TYPE_FLAG_EXTERNAL_IMAGE) ||
                    (currentBinding->type_description->type_flags & SPV_REFLECT_TYPE_FLAG_EXTERNAL_SAMPLED_IMAGE))
                {
                    bool isArray = (currentBinding->type_description->type_flags & SPV_REFLECT_TYPE_FLAG_ARRAY);
                    // entry.textureViewType = VulkanUtil::SpvDimToTextureViewType(currentBinding->image.dim, isArray); // 暂时不需要这个信息
                }
            }
        }
    }
}

VkPipelineShaderStageCreateInfo VulkanRHIShader::GetShaderStageCreateInfo()
{
    VkPipelineShaderStageCreateInfo shaderStage = {};
    shaderStage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    shaderStage.stage = VulkanUtil::ShaderFrequencyToVkStageFlagBits(info.frequency);
    shaderStage.module = handle;
    shaderStage.pName = info.entry.c_str();

    return shaderStage;
}

void VulkanRHIShader::Destroy()
{
    vkDestroyShaderModule(Backend()->GetLogicalDevice(), handle, nullptr);
}

VulkanRHIShaderBindingTable::VulkanRHIShaderBindingTable(const RHIShaderBindingTableInfo& info, VulkanRHIBackend& backend)
: RHIShaderBindingTable(info)
{
    if (!info.rayGenGroups.empty())
        debugName = ResourceCast(info.rayGenGroups.front())->GetInfo().debugName;    // 诊断命名沿用首个raygen shader的名

    struct HitGroupInfo
    {
        VkPipelineShaderStageCreateInfo* closestHitStage = nullptr;
        VkPipelineShaderStageCreateInfo* anyHitStage = nullptr;
        VkPipelineShaderStageCreateInfo* intersectionStage = nullptr;
    };

    std::vector<VkPipelineShaderStageCreateInfo>    rayGenStages;
    std::vector<VkPipelineShaderStageCreateInfo>    missStages;
    std::vector<VkPipelineShaderStageCreateInfo>    hitStages;
    std::vector<HitGroupInfo>                       hitGroupInfos;

    for(auto& shader : info.rayGenGroups)
    {
        rayGenStages.push_back(ResourceCast(shader)->GetShaderStageCreateInfo());
    }
    for(auto& shader : info.missGroups)
    {
        missStages.push_back(ResourceCast(shader)->GetShaderStageCreateInfo());
    }
    for(auto& shaders : info.hitGroups)
    {
        HitGroupInfo groupInfo = {};

        assert(shaders.closestHitShader != nullptr);
        {
            hitStages.push_back(ResourceCast(shaders.closestHitShader)->GetShaderStageCreateInfo());
            groupInfo.closestHitStage = &hitStages.back();
        }
        if(shaders.anyHitShader != nullptr)
        {
            hitStages.push_back(ResourceCast(shaders.anyHitShader)->GetShaderStageCreateInfo());
            groupInfo.closestHitStage = &hitStages.back();
        }
        if(shaders.intersectionShader != nullptr)
        {
            hitStages.push_back(ResourceCast(shaders.intersectionShader)->GetShaderStageCreateInfo());
            groupInfo.closestHitStage = &hitStages.back();
        }

        hitGroupInfos.push_back(groupInfo);
    }
    rayGenGroupSize = rayGenStages.size();
    hitGroupSize = hitGroupInfos.size();
    rayMissGroupSize = missStages.size();

    // Ray gen shaders
    for (auto& stage : rayGenStages)
    {
        VkRayTracingShaderGroupCreateInfoKHR shaderGroup{};
        shaderGroup.sType = VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR;
        shaderGroup.type = VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR;
        shaderGroup.generalShader = stages.size();
        shaderGroup.closestHitShader = VK_SHADER_UNUSED_KHR;
        shaderGroup.anyHitShader = VK_SHADER_UNUSED_KHR;
        shaderGroup.intersectionShader = VK_SHADER_UNUSED_KHR;

        stages.push_back(stage);
        groups.push_back(shaderGroup);
    }

    // Ray miss shaders
    for (auto& stage : missStages)
    {
        VkRayTracingShaderGroupCreateInfoKHR shaderGroup{};
        shaderGroup.sType = VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR;
        shaderGroup.type = VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR;
        shaderGroup.generalShader = stages.size();
        shaderGroup.closestHitShader = VK_SHADER_UNUSED_KHR;
        shaderGroup.anyHitShader = VK_SHADER_UNUSED_KHR;
        shaderGroup.intersectionShader = VK_SHADER_UNUSED_KHR;

        stages.push_back(stage);
        groups.push_back(shaderGroup);
    }

    // Ray hit shaders
    for (auto& group : hitGroupInfos)
    {
        VkRayTracingShaderGroupCreateInfoKHR shaderGroup{};
        shaderGroup.sType = VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR;
        shaderGroup.type = VK_RAY_TRACING_SHADER_GROUP_TYPE_TRIANGLES_HIT_GROUP_KHR;
        shaderGroup.generalShader = VK_SHADER_UNUSED_KHR;
        shaderGroup.closestHitShader = stages.size();
        shaderGroup.anyHitShader = VK_SHADER_UNUSED_KHR;
        shaderGroup.intersectionShader = VK_SHADER_UNUSED_KHR;

        stages.push_back(*group.closestHitStage);

        if (group.anyHitStage)
        {
            shaderGroup.anyHitShader = stages.size();
            stages.push_back(*group.anyHitStage);
        }

        if (group.intersectionStage)
        {
            shaderGroup.intersectionShader = stages.size();
            stages.push_back(*group.intersectionStage);
        }

        groups.push_back(shaderGroup);
    }
}

void VulkanRHIShaderBindingTable::Destroy()
{

}

VulkanRHITopLevelAccelerationStructure::VulkanRHITopLevelAccelerationStructure(const RHITopLevelAccelerationStructureInfo& info, VulkanRHIBackend& backend)
: RHITopLevelAccelerationStructure(info)
{
    instanceBuffer = backend.CreateBuffer({
        .size = sizeof(VkAccelerationStructureInstanceKHR) * info.maxInstance,
        .memoryUsage = MEMORY_USAGE_CPU_TO_GPU,
        .type = RESOURCE_TYPE_RW_BUFFER | RESOURCE_TYPE_RAY_TRACING,
        .creationFlag = BUFFER_CREATION_PERSISTENT_MAP});
    instanceBuffer->SetDebugName("TLAS_InstanceBuffer");   

    // 0. 数据结构（局部量：单函数构建后无跨阶段状态，不再作为成员保存）
    // 填充顶层加速结构使用的几何信息（只有一个），使用的图元是VK_GEOMETRY_TYPE_INSTANCES_KHR
    VkAccelerationStructureGeometryKHR geometry = {};
    geometry.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
    geometry.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
    geometry.flags = 0;
    geometry.geometry.instances.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
    geometry.geometry.instances.arrayOfPointers = VK_FALSE;
    geometry.geometry.instances.data.deviceAddress = VulkanUtil::GetBufferDeviceAddress(ResourceCast(instanceBuffer)->GetHandle(), backend.GetLogicalDevice());

    // 构建加速结构的信息（flags创建期烧死）
    VkAccelerationStructureBuildGeometryInfoKHR buildGeometryInfo = {};
    buildGeometryInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
    buildGeometryInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;			// 顶层
    buildGeometryInfo.flags = VulkanUtil::RHIBuildFlagsToVk(info.flags);
    buildGeometryInfo.geometryCount = 1;											// 只有一个几何信息，就是顶层的
    buildGeometryInfo.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;       // 构建
    buildGeometryInfo.pGeometries = &geometry;
    buildGeometryInfo.srcAccelerationStructure = VK_NULL_HANDLE;
    buildGeometryInfo.dstAccelerationStructure = VK_NULL_HANDLE;

    // 1. 获取需要分配的buffer的尺寸信息（按maxInstance超额分配）
    VkAccelerationStructureBuildSizesInfoKHR buildSize = {};
    buildSize.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
    {
        uint32_t primitiveCount = info.maxInstance;

        vkGetAccelerationStructureBuildSizesKHR(
            backend.GetLogicalDevice(),
            VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
            &buildGeometryInfo,
            &primitiveCount,
            &buildSize);
    }

    // 2. 创建加速结构
    {
        accelerationStructureBuffer = backend.CreateBuffer({
            .size = buildSize.accelerationStructureSize,
            .memoryUsage = MEMORY_USAGE_GPU_ONLY,
            .type = RESOURCE_TYPE_RAY_TRACING,
            .creationFlag = 0});
        accelerationStructureBuffer->SetDebugName("TLAS_Storage");   

        VkAccelerationStructureCreateInfoKHR createInfo{};
        createInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
        createInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
        createInfo.size = buildSize.accelerationStructureSize;
        createInfo.buffer = ResourceCast(accelerationStructureBuffer)->GetHandle();
        createInfo.offset = 0;

        // 此处仅创建了加速结构，并没有实际构建（分配了空间，还没往里填数据）
        if (vkCreateAccelerationStructureKHR(backend.GetLogicalDevice(), &createInfo, nullptr, &handle) != VK_SUCCESS)
        {
            LOG_FATAL("Failed to create Acceleration Structure!");
        }

        // 获取加速结构地址
        VkAccelerationStructureDeviceAddressInfoKHR accelerationDeviceAddressInfo{};
        accelerationDeviceAddressInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
        accelerationDeviceAddressInfo.accelerationStructure = handle;
        address = vkGetAccelerationStructureDeviceAddressKHR(backend.GetLogicalDevice(), &accelerationDeviceAddressInfo);
    }

    // 3. 创建构建过程需要使用的scratch buffer（UPDATE的scratch可大于BUILD的，取大者）
    {
        uint32_t scratchSize = buildSize.updateScratchSize > buildSize.buildScratchSize ?
                                buildSize.updateScratchSize : buildSize.buildScratchSize;
        scratchBuffer = backend.CreateBuffer({
            .size = scratchSize,
            .memoryUsage = MEMORY_USAGE_CPU_TO_GPU,
            .type = RESOURCE_TYPE_RW_BUFFER,
            .creationFlag = BUFFER_CREATION_PERSISTENT_MAP | BUFFER_CREATION_FORCE_ALIGNMENT}); // scratch buffer有内存对齐的要求
        scratchBuffer->SetDebugName("TLAS_Scratch");   
    }

    // 4. 空instance BUILD（inline原始录制，BLAS构造同构姿势）：占住"已构建"合法态，
    //    禁用TLASUpdatePass时描述符绑定的AS仍有效；首帧行为与无空BUILD等价（instance数≠0必降级BUILD）
    {
        buildGeometryInfo.dstAccelerationStructure = handle;
        buildGeometryInfo.scratchData.deviceAddress = VulkanUtil::GetBufferDeviceAddress(ResourceCast(scratchBuffer)->GetHandle(), backend.GetLogicalDevice());

        VkAccelerationStructureBuildRangeInfoKHR buildRangeInfo = {};
        buildRangeInfo.primitiveCount = 0;
        buildRangeInfo.primitiveOffset = 0;
        buildRangeInfo.firstVertex = 0;
        buildRangeInfo.transformOffset = 0;
        const VkAccelerationStructureBuildRangeInfoKHR* pBuildRange = &buildRangeInfo;

        auto immediateCommandContest = backend.GetImmediateCommandContest();
        vkCmdBuildAccelerationStructuresKHR(
            immediateCommandContest->GetHandle(),
            1,
            &buildGeometryInfo,
            &pBuildRange);     //在这个指令处真正完成构建
        immediateCommandContest->Flush();
    }
}

void VulkanRHITopLevelAccelerationStructure::Destroy()
{
    vkDestroyAccelerationStructureKHR(Backend()->GetLogicalDevice(), handle, nullptr);
}

VulkanRHIBottomLevelAccelerationStructure::VulkanRHIBottomLevelAccelerationStructure(const RHIBottomLevelAccelerationStructureInfo& info, VulkanRHIBackend& backend)
: RHIBottomLevelAccelerationStructure(info)
{
    VkDeviceOrHostAddressConstKHR vertexBufferDeviceAddress{};
    VkDeviceOrHostAddressConstKHR indexBufferDeviceAddress{};
    vertexBufferDeviceAddress.deviceAddress = VulkanUtil::GetBufferDeviceAddress(ResourceCast(info.vertexBuffer)->GetHandle(), backend.GetLogicalDevice());
    indexBufferDeviceAddress.deviceAddress = VulkanUtil::GetBufferDeviceAddress(ResourceCast(info.indexBuffer)->GetHandle(), backend.GetLogicalDevice());

    // 几何组装——逻辑在VulkanUtil::PushBlasTriangleGeometry
    std::vector<VkAccelerationStructureGeometryKHR> geometries;
    std::vector<VkAccelerationStructureBuildRangeInfoKHR> buildRanges;
    std::vector<uint32_t> maxPrimitiveCounts;
    if(info.geometrySlices.empty())
        LOG_FATAL("BLAS with empty geometrySlices: section windows are the only geometry form (v2 knife1), zero-geometry AS build is illegal");
    for(const auto& slice : info.geometrySlices)
        VulkanUtil::PushBlasTriangleGeometry(geometries, buildRanges, maxPrimitiveCounts, info, vertexBufferDeviceAddress, indexBufferDeviceAddress, slice.triangleNum, slice.indexOffset);

    // 0. 数据结构
    // 构建加速结构的信息
    VkAccelerationStructureBuildGeometryInfoKHR buildGeometryInfo = {};
    buildGeometryInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
    buildGeometryInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
    buildGeometryInfo.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
    buildGeometryInfo.flags = VulkanUtil::RHIBuildFlagsToVk(info.buildFlags);
    buildGeometryInfo.geometryCount = (uint32_t)geometries.size();
    buildGeometryInfo.pGeometries = geometries.data();


    // 1. 获取需要分配的buffer的尺寸信息
    VkAccelerationStructureBuildSizesInfoKHR buildSize = {};
    buildSize.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
    vkGetAccelerationStructureBuildSizesKHR(
        backend.GetLogicalDevice(),
        VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
        &buildGeometryInfo,
        maxPrimitiveCounts.data(),
        &buildSize);


    // 2. 创建加速结构
    accelerationStructureBuffer = backend.CreateBuffer({
        .size = buildSize.accelerationStructureSize,
        .memoryUsage = MEMORY_USAGE_GPU_ONLY,
        .type = RESOURCE_TYPE_RAY_TRACING,
        .creationFlag = 0});

    VkAccelerationStructureCreateInfoKHR createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
    createInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
    createInfo.size = accelerationStructureBuffer->GetInfo().size;
    createInfo.buffer = ResourceCast(accelerationStructureBuffer)->GetHandle();
    createInfo.offset = 0;

    // 此处仅创建了加速结构，并没有实际构建（分配了空间，还没往里填数据）
    if (vkCreateAccelerationStructureKHR(backend.GetLogicalDevice(), &createInfo, nullptr, &handle) != VK_SUCCESS)
    {
        LOG_FATAL("Failed to create Acceleration Structure!");
    }

    // 获取加速结构地址
    VkAccelerationStructureDeviceAddressInfoKHR accelerationDeviceAddressInfo{};
    accelerationDeviceAddressInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
    accelerationDeviceAddressInfo.accelerationStructure = handle;
    address = vkGetAccelerationStructureDeviceAddressKHR(backend.GetLogicalDevice(), &accelerationDeviceAddressInfo);


    // 3. 创建构建过程需要使用的scratch buffer
    RHIBufferRef scratchBuffer = backend.CreateBuffer({
        .size = buildSize.buildScratchSize,
        .memoryUsage = MEMORY_USAGE_CPU_TO_GPU,
        .type = RESOURCE_TYPE_RW_BUFFER,
        .creationFlag = BUFFER_CREATION_PERSISTENT_MAP | BUFFER_CREATION_FORCE_ALIGNMENT}); // scratch buffer有内存对齐的要求


    // 4. 命令执行加速结构创建
    // 补齐构建所需的信息（需要构建的加速结构，和scratch buffer）
    buildGeometryInfo.srcAccelerationStructure = VK_NULL_HANDLE;
    buildGeometryInfo.dstAccelerationStructure = handle;
    buildGeometryInfo.scratchData.deviceAddress = VulkanUtil::GetBufferDeviceAddress(ResourceCast(scratchBuffer)->GetHandle(), backend.GetLogicalDevice());
    const VkAccelerationStructureBuildRangeInfoKHR* pBuildRanges = buildRanges.data();

    auto immediateCommandContest = backend.GetImmediateCommandContest();    
    vkCmdBuildAccelerationStructuresKHR(
        immediateCommandContest->GetHandle(),
        1,
        &buildGeometryInfo,
        &pBuildRanges);     //在这个指令处真正完成构建
    immediateCommandContest->Flush();


    // 5. 回收scratch buffer内存，自动完成
}

void VulkanRHIBottomLevelAccelerationStructure::Destroy()
{
    vkDestroyAccelerationStructureKHR(Backend()->GetLogicalDevice(), handle, nullptr);
}

// clasp
VulkanRHIClusterAccelerationStructurePool::VulkanRHIClusterAccelerationStructurePool(const RHIClusterAccelerationStructureInfoNV& info, VulkanRHIBackend& backend)
    : RHIClusterAccelerationStructurePool(info)
{
    const std::vector<RHIClusterBuildDescNV>& descs = info.descs;
    const uint32_t count = (uint32_t)descs.size();
    if(count == 0) LOG_FATAL("[CLAS] clasp build with zero clusters (caller should guard empty descs)!");
    // 扩展/入口支持检查——探测处（CreatePhysicalDevice）已当场FATAL
    // 直接失败，无fallback形态），到达此处=支持恒成立

    VkDevice logicalDevice = backend.GetLogicalDevice();
    const VkPhysicalDeviceClusterAccelerationStructurePropertiesNV& props = backend.GetClusterAccelerationStructureProperties();

    uint32_t maxTri = 0, maxVert = 0, maxGeomIdx = 0;
    uint64_t totalTri = 0, totalVert = 0;
    for(const auto& d : descs)
    {
        maxTri = d.triangleCount > maxTri ? d.triangleCount : maxTri;
        maxVert = d.vertexCount > maxVert ? d.vertexCount : maxVert;
        maxGeomIdx = d.geometryIndexBase > maxGeomIdx ? d.geometryIndexBase : maxGeomIdx;
        totalTri += d.triangleCount;
        totalVert += d.vertexCount;
    }

    // 超限=FATAL清晰报错——无fallback裁定，宁死不哑
    if(maxTri > props.maxTrianglesPerCluster || maxVert > props.maxVerticesPerCluster)
        LOG_FATAL("[CLAS] cluster shape exceeds device limits: maxTri %u (device %u), maxVert %u (device %u)",
            maxTri, props.maxTrianglesPerCluster, maxVert, props.maxVerticesPerCluster);
    // geometryIndex上限=设备属性maxClusterGeometryIndex
    if(maxGeomIdx > 0 && maxGeomIdx >= props.maxClusterGeometryIndex)
        LOG_FATAL("[CLAS] geometryIndexBase %u exceeds device maxClusterGeometryIndex %u",
            maxGeomIdx, props.maxClusterGeometryIndex);

    // opInput：批量约束（上限从实际簇形状取——尺寸查询按此保守化）
    VkClusterAccelerationStructureTriangleClusterInputNV triInput = {};
    triInput.sType = VK_STRUCTURE_TYPE_CLUSTER_ACCELERATION_STRUCTURE_TRIANGLE_CLUSTER_INPUT_NV;
    triInput.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;                 // 页位置段f32×3直引
    triInput.maxGeometryIndexValue = maxGeomIdx > 1 ? maxGeomIdx : 1;   // UE填1（生产行为不变）；A′探针喂异值时放宽到实际max
    triInput.maxClusterUniqueGeometryCount = 1;
    triInput.maxClusterTriangleCount = maxTri;
    triInput.maxClusterVertexCount = maxVert;
    triInput.maxTotalTriangleCount = (uint32_t)totalTri;
    triInput.maxTotalVertexCount = (uint32_t)totalVert;
    triInput.minPositionTruncateBitCount = 0;                           // 不量化（页f32全精度）

    // 1. 尺寸双查询
    VkAccelerationStructureBuildSizesInfoKHR sizeOne = {}, sizeBatch = {};
    sizeOne.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
    sizeBatch.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
    {
        VkClusterAccelerationStructureInputInfoNV inputOne = VulkanUtil::MakeClusterTriangleClusterInputInfo(triInput, 1);
        vkGetClusterAccelerationStructureBuildSizesNV(logicalDevice, &inputOne, &sizeOne);
        VkClusterAccelerationStructureInputInfoNV inputBatch = VulkanUtil::MakeClusterTriangleClusterInputInfo(triInput, count);
        vkGetClusterAccelerationStructureBuildSizesNV(logicalDevice, &inputBatch, &sizeBatch);
    }

    const uint32_t align = props.clusterByteAlignment ? props.clusterByteAlignment : 256;
    const uint64_t stride = (sizeOne.accelerationStructureSize + align - 1) / align * align;
    const uint64_t poolBytes = stride * count;

    std::cout << "[CLAS] " << count << " clusters: per-AS worst " << sizeOne.accelerationStructureSize
              << "B, stride " << stride << "B (align " << align << "), pool " << (poolBytes / 1024) << "KB"
              << " | scratch " << sizeBatch.buildScratchSize << "B (batch-scaled: linear in count, ~136B/cluster)" << std::endl;

    // 2. 目的地池
    poolBuffer = backend.CreateBuffer({
        .size = poolBytes,
        .memoryUsage = MEMORY_USAGE_GPU_ONLY,
        .type = RESOURCE_TYPE_RAY_TRACING,
        .creationFlag = BUFFER_CREATION_FORCE_ALIGNMENT});
    poolBuffer->SetDebugName("CLASPool_" + std::to_string(poolBytes / 1024) + "KB");   // 刀E：命名后置API
    const uint64_t poolAddress = VulkanUtil::GetBufferDeviceAddress(ResourceCast(poolBuffer)->GetHandle(), logicalDevice);

    // 3. dstAddresses/dstSizes/srcInfos 三件GPU侧数组（CPU_TO_GPU持久映射；EXPLICIT=驱动从这读目的地址）。
    //    dstAddressesArray要ACCELERATION_STRUCTURE_STORAGE、
    //    srcInfosArray要BUILD_INPUT_READ_ONLY——RESOURCE_TYPE_RAY_TRACING一枚携三件（SBT+两AS位，VulkanUtil:501）
    RHIBufferRef dstAddrBuffer = backend.CreateBuffer({
        .size = (uint64_t)count * 8,
        .memoryUsage = MEMORY_USAGE_CPU_TO_GPU,
        .type = RESOURCE_TYPE_RW_BUFFER | RESOURCE_TYPE_RAY_TRACING,
        .creationFlag = BUFFER_CREATION_PERSISTENT_MAP});
    RHIBufferRef dstSizeBuffer = backend.CreateBuffer({
        .size = (uint64_t)count * 4,
        .memoryUsage = MEMORY_USAGE_CPU_TO_GPU,
        .type = RESOURCE_TYPE_RW_BUFFER | RESOURCE_TYPE_RAY_TRACING,
        .creationFlag = BUFFER_CREATION_PERSISTENT_MAP});
    RHIBufferRef srcInfoBuffer = backend.CreateBuffer({
        .size = (uint64_t)count * sizeof(VkClusterAccelerationStructureBuildTriangleClusterInfoNV),
        .memoryUsage = MEMORY_USAGE_CPU_TO_GPU,
        .type = RESOURCE_TYPE_RW_BUFFER | RESOURCE_TYPE_RAY_TRACING,
        .creationFlag = BUFFER_CREATION_PERSISTENT_MAP});

    const uint64_t sourceAddress = VulkanUtil::GetBufferDeviceAddress(ResourceCast(info.vertexSourceBuffer)->GetHandle(), logicalDevice);
    const uint64_t indexSourceAddress = VulkanUtil::GetBufferDeviceAddress(ResourceCast(info.indexSourceBuffer)->GetHandle(), logicalDevice);

    // geometryIndexAndFlagsBuffer——UE每三角喂（SegmentIndex stride4，NaniteClusterRayTracing.usf:556
    //   的NULL分支if(false)从未走过），驱动NULL路径疑似缺测试→喂全零packed值（geometryIndex=0/flags=0；射线侧
    //   gl_RayFlagsOpaqueEXT已保不透明语义）。stride=4
    geometryFlagsBuffer = backend.CreateBuffer({
        .size = totalTri ? totalTri * 4 : 4,
        .memoryUsage = MEMORY_USAGE_CPU_TO_GPU,
        .type = RESOURCE_TYPE_RW_BUFFER | RESOURCE_TYPE_RAY_TRACING,
        .creationFlag = BUFFER_CREATION_PERSISTENT_MAP});
    geometryFlagsBuffer->SetDebugName("CLASGeomFlags");
    // per-triangle packed={geometryIndex:24, reserved:5, flags:3}恒全零（geometryIndex=0/无flags——UE对照案2喂法）
    memset(geometryFlagsBuffer->Map(), 0, totalTri ? (size_t)(totalTri * 4) : 4);
    const uint64_t geometryFlagsAddress = VulkanUtil::GetBufferDeviceAddress(ResourceCast(geometryFlagsBuffer)->GetHandle(), logicalDevice);

    std::vector<VkClusterAccelerationStructureBuildTriangleClusterInfoNV> infos(count);
    uint64_t geometryFlagsCursor = 0;
    for(uint32_t i = 0; i < count; i++)
    {
        const RHIClusterBuildDescNV& d = descs[i];
        VkClusterAccelerationStructureBuildTriangleClusterInfoNV& infoNV = infos[i];
        infoNV.clusterID = d.clusterID;                                   // 命中侧原样返回{page:16,clusterInPage:16}
        infoNV.clusterFlags = 0;
        infoNV.triangleCount = d.triangleCount;
        infoNV.vertexCount = d.vertexCount;
        infoNV.positionTruncateBitCount = d.positionTruncateBitCount;   // desc驱动（默认0=生产行为不变）
        infoNV.indexType = VK_CLUSTER_ACCELERATION_STRUCTURE_INDEX_FORMAT_32BIT_NV;   // UE只走32bit路径=StreamOut物化；16bit路径疑似缺测试）
        infoNV.opacityMicromapIndexType = 0;
        infoNV.baseGeometryIndexAndGeometryFlags.geometryIndex = 0;
        infoNV.baseGeometryIndexAndGeometryFlags.geometryFlags = VK_CLUSTER_ACCELERATION_STRUCTURE_GEOMETRY_OPAQUE_BIT_NV;
        infoNV.indexBufferStride = 4;                     // UE只走32bit+stride4）
        infoNV.vertexBufferStride = 12;
        infoNV.geometryIndexAndFlagsBufferStride = 4;                     // 每三角packed值
        infoNV.opacityMicromapIndexBufferStride = 0;
        infoNV.indexBuffer = indexSourceAddress + d.indexByteOffset;
        infoNV.vertexBuffer = sourceAddress + d.vertexByteOffset;
        infoNV.geometryIndexAndFlagsBuffer = geometryFlagsAddress + geometryFlagsCursor;    // 逐三角
        infoNV.opacityMicromapArray = 0;
        infoNV.opacityMicromapIndexBuffer = 0;
        geometryFlagsCursor += (uint64_t)d.triangleCount * 4;

        ((uint64_t*)dstAddrBuffer->Map())[i] = poolAddress + stride * i;    // EXPLICIT：逐簇目的地址（stride对齐）
        ((uint32_t*)dstSizeBuffer->Map())[i] = (uint32_t)sizeOne.accelerationStructureSize;
    }
    memcpy(srcInfoBuffer->Map(), infos.data(), infos.size() * sizeof(infos[0]));

    // 4. scratch（对齐要求，同KHR scratch惯例）
    RHIBufferRef scratchBuffer = backend.CreateBuffer({
        .size = sizeBatch.buildScratchSize ? sizeBatch.buildScratchSize : 1,
        .memoryUsage = MEMORY_USAGE_CPU_TO_GPU,
        .type = RESOURCE_TYPE_RW_BUFFER,
        .creationFlag = BUFFER_CREATION_PERSISTENT_MAP | BUFFER_CREATION_FORCE_ALIGNMENT});

    // 5. 构建命令（唯一入口vkCmdBuildClusterAccelerationStructureIndirectNV；host侧count=count）
    VkClusterAccelerationStructureCommandsInfoNV commands = {};
    commands.sType = VK_STRUCTURE_TYPE_CLUSTER_ACCELERATION_STRUCTURE_COMMANDS_INFO_NV;
    commands.input = VulkanUtil::MakeClusterTriangleClusterInputInfo(triInput, count);
    commands.dstImplicitData = 0;                                       
    commands.scratchData = VulkanUtil::GetBufferDeviceAddress(ResourceCast(scratchBuffer)->GetHandle(), logicalDevice);
    commands.dstAddressesArray = { VulkanUtil::GetBufferDeviceAddress(ResourceCast(dstAddrBuffer)->GetHandle(), logicalDevice), 8, (uint64_t)count * 8 };
    commands.dstSizesArray = { VulkanUtil::GetBufferDeviceAddress(ResourceCast(dstSizeBuffer)->GetHandle(), logicalDevice), 4, (uint64_t)count * 4 };
    commands.srcInfosArray = { VulkanUtil::GetBufferDeviceAddress(ResourceCast(srcInfoBuffer)->GetHandle(), logicalDevice),
        sizeof(VkClusterAccelerationStructureBuildTriangleClusterInfoNV),
        (uint64_t)count * sizeof(VkClusterAccelerationStructureBuildTriangleClusterInfoNV) };
    commands.srcInfosCount = 0;                                         // 0=count走host侧maxAccelerationStructureCount
    commands.addressResolutionFlags = 0;                                // 全host已知，无indirect

    auto immediateCommandContest = backend.GetImmediateCommandContest();
    vkCmdBuildClusterAccelerationStructureIndirectNV(immediateCommandContest->GetHandle(), &commands);
    immediateCommandContest->Flush();

    // 6. 逐簇地址（pool基址+固定stride——薄顶盖引用/命中解页的稳定钥匙）。
    //    池宿主/索引暂存/geometryFlags保活=资源成员（原"调用方保活"纪律随资源化收编）
    indexSourceBuffer = info.indexSourceBuffer;
    clusterAddresses.resize(count);
    for(uint32_t i = 0; i < count; i++)
        clusterAddresses[i] = poolAddress + stride * i;
}

// cblas
VulkanRHIClusterBottomLevelStructure::VulkanRHIClusterBottomLevelStructure(const RHIClusterBottomLevelStructureInfo& info, VulkanRHIBackend& backend)
    : RHIClusterBottomLevelStructure(info)
{
    arenaBuffer = info.arenaBuffer;   // 保活（对象生存期绑定池buffer）

    VkAccelerationStructureCreateInfoKHR createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
    createInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
    createInfo.size = info.size;
    createInfo.buffer = ResourceCast(info.arenaBuffer)->GetHandle();
    createInfo.offset = info.offset;

    VkDevice logicalDevice = backend.GetLogicalDevice();
    if (vkCreateAccelerationStructureKHR(logicalDevice, &createInfo, nullptr, &handle) != VK_SUCCESS)
    {
        LOG_FATAL("Failed to create Cluster BottomLevel Structure object (VUID-12281 registration)!");
    }

    VkAccelerationStructureDeviceAddressInfoKHR addressInfo{};
    addressInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
    addressInfo.accelerationStructure = handle;
    address = vkGetAccelerationStructureDeviceAddressKHR(logicalDevice, &addressInfo);

    // official==raw校验（数值地址=buffer设备地址+offset与裸地址一致——不一致=槽基偏移算错类错误，当场爆）
    const uint64_t raw = VulkanUtil::GetBufferDeviceAddress(ResourceCast(info.arenaBuffer)->GetHandle(), logicalDevice) + info.offset;
    if ((uint64_t)address != raw)
    {
        LOG_FATAL("[CLAS] cblas official address mismatch: official %llu != raw %llu (carve offset arithmetic broken)",
            (unsigned long long)address, (unsigned long long)raw);
    }
}

void VulkanRHIClusterBottomLevelStructure::Destroy()
{
    if(handle != VK_NULL_HANDLE)
        vkDestroyAccelerationStructureKHR(Backend()->GetLogicalDevice(), handle, nullptr);
    handle = VK_NULL_HANDLE;
}

//根签名，描述符 ////////////////////////////////////////////////////////////////////////////////////////////////////////

VulkanRHIRootSignature::VulkanRHIRootSignature(const RHIRootSignatureInfo& info, VulkanRHIBackend& backend)
: RHIRootSignature(info)
{
    for(const ShaderResourceEntry& entry : info.GetEntries())
    {
        //描述符布局绑定信息
        VkDescriptorSetLayoutBinding layoutBinding = {};
        layoutBinding.binding = entry.binding;
        layoutBinding.stageFlags = VulkanUtil::ShaderFrequencyToVkStageFlags(entry.frequency);
        layoutBinding.descriptorType = VulkanUtil::ResourceTypeToVk(entry.type);
        layoutBinding.descriptorCount = entry.size == 0 ? 8192 : entry.size;    //指定该绑定处的描述符数量，>1为数组（一个layout多个binding，一个binding多个descriptor）
                                                                                //开启扩展后为最大可能的数量，且这种binding必须在layout的最后  
        layoutBinding.pImmutableSamplers = nullptr;

        if(setInfos.size() < entry.set + 1) setInfos.resize(entry.set + 1);
        setInfos[entry.set].bindings.push_back(layoutBinding);
    }

    for(SetInfo& set : setInfos)
    {
        if (set.bindings.size() > 0) 
        {
            //描述符布局信息
            VkDescriptorSetLayoutCreateInfo layoutInfo;
            layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
            layoutInfo.bindingCount = (uint32_t)set.bindings.size();
            layoutInfo.pBindings = set.bindings.data();
            layoutInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT_EXT;  //TODO 使得描述符可以实时更新

            // 启用可变大小描述符数量标志位
            //VkDescriptorBindingFlagsEXT descriptorBindingFlags = VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT_EXT;
            std::vector<VkDescriptorBindingFlagsEXT> descriptorBindingFlags = {};
            descriptorBindingFlags.resize((uint32_t)set.bindings.size());
            for (auto& descriptorBindingFlag : descriptorBindingFlags)
            {
                descriptorBindingFlag = VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT;  //允许 Variable Descriptor binding 的 Descriptor 在没有被动态访问时不指定为有效的描述符
            }
            
            // 用于bindless创建可变的binding descriptor数目
            VkDescriptorSetLayoutBindingFlagsCreateInfo setLayoutBindingFlags{};
            setLayoutBindingFlags.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO;
            setLayoutBindingFlags.bindingCount = (uint32_t)set.bindings.size();
            setLayoutBindingFlags.pBindingFlags = descriptorBindingFlags.data();

            // 指定 Descriptor Set Layout CreateInfo 扩展
            layoutInfo.pNext = &setLayoutBindingFlags;

            if (vkCreateDescriptorSetLayout(backend.GetLogicalDevice(), &layoutInfo, nullptr, &set.layout) != VK_SUCCESS)
            {
                LOG_FATAL("Failed to create descriptor set layout!");
            }
        }
        else
        {
            // 稀疏签名（如只声明set1/set2的pass根签名）：空set也创建空layout占位。
            VkDescriptorSetLayoutCreateInfo emptyLayoutInfo = {};
            emptyLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
            emptyLayoutInfo.bindingCount = 0;
            if (vkCreateDescriptorSetLayout(backend.GetLogicalDevice(), &emptyLayoutInfo, nullptr, &set.layout) != VK_SUCCESS)
            {
                LOG_FATAL("Failed to create empty descriptor set layout!");
            }
        }
    }
}

RHIDescriptorSetRef VulkanRHIRootSignature::CreateDescriptorSet(uint32_t set)
{
    if(setInfos.size() > set && setInfos[set].bindings.size() > 0)
    {
        RHIDescriptorSetRef descriptorSet = std::make_shared<VulkanRHIDescriptorSet>(setInfos[set].layout, *Backend());
        Backend()->RegisterResource(descriptorSet);

        // 静态采样器播种（声明即绑定）：RS声明表中的采样器在set创建时写入对应binding。
        // 创建期一次写入即长期有效（池化set跨帧复用时由RDG描述符池幂等重播兜底——池键只含entries）
        for (const RHIStaticSampler& staticSampler : info.GetStaticSamplers())
        {
            if (staticSampler.set != set || staticSampler.sampler == nullptr) continue;
            descriptorSet->UpdateDescriptor({
                .binding = staticSampler.binding,
                .index = staticSampler.index,
                .resourceType = RESOURCE_TYPE_SAMPLER,
                .sampler = staticSampler.sampler});
        }

        return descriptorSet;
    }

    LOG_DEBUG("Unable to find descriptor info!");
    return nullptr;
}

void VulkanRHIRootSignature::Destroy()
{
    for(SetInfo& set : setInfos)
    {
        vkDestroyDescriptorSetLayout(Backend()->GetLogicalDevice(), set.layout, nullptr);
    } 
}

VulkanRHIDescriptorSet::VulkanRHIDescriptorSet(VkDescriptorSetLayout setLayout, VulkanRHIBackend& backend)
: RHIDescriptorSet()
{
    //描述符集合信息
    VkDescriptorSetLayout layouts[] = { setLayout };

    VkDescriptorSetAllocateInfo allocInfo = {};
    allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool = backend.GetDescriptorPool();      //指定描述符池
    allocInfo.descriptorSetCount = 1;
    allocInfo.pSetLayouts = layouts;                                //指定描述符集合的布局

    if (vkAllocateDescriptorSets(backend.GetLogicalDevice(), &allocInfo, &handle) != VK_SUCCESS) 
    {
        LOG_FATAL("Failed to allocate descriptor set!");
    }
}

RHIDescriptorSet& VulkanRHIDescriptorSet::UpdateDescriptor(const RHIDescriptorUpdateInfo& descriptorUpdateInfo)
{
    //更新写入信息
    VkWriteDescriptorSet descriptorWrite = {};
    descriptorWrite.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    descriptorWrite.dstSet = handle;
    descriptorWrite.dstBinding = descriptorUpdateInfo.binding;
    descriptorWrite.dstArrayElement = descriptorUpdateInfo.index;
    descriptorWrite.descriptorType = VulkanUtil::ResourceTypeToVk(descriptorUpdateInfo.resourceType);
    descriptorWrite.descriptorCount = 1;
    
    VkDescriptorImageInfo imageDescriptor = {};
    VkDescriptorBufferInfo bufferDescriptor = {};
    VkWriteDescriptorSetAccelerationStructureKHR accelerationDescriptor = {};

    switch (descriptorUpdateInfo.resourceType) {

    case RESOURCE_TYPE_SAMPLER:
        imageDescriptor.sampler = ResourceCast(descriptorUpdateInfo.sampler)->GetHandle();
        descriptorWrite.pImageInfo = &imageDescriptor;
        break;
        
    case RESOURCE_TYPE_TEXTURE:
	case RESOURCE_TYPE_RW_TEXTURE:
    case RESOURCE_TYPE_TEXTURE_CUBE:
        imageDescriptor.imageView = ResourceCast(descriptorUpdateInfo.textureView)->GetHandle();
        imageDescriptor.imageLayout = VulkanUtil::DescriptorToImageLayout(descriptorUpdateInfo.state, descriptorUpdateInfo.resourceType);
        descriptorWrite.pImageInfo = &imageDescriptor;
        break;

	case RESOURCE_TYPE_COMBINED_IMAGE_SAMPLER:
        imageDescriptor.sampler = ResourceCast(descriptorUpdateInfo.sampler)->GetHandle();
        imageDescriptor.imageView = ResourceCast(descriptorUpdateInfo.textureView)->GetHandle();
        imageDescriptor.imageLayout = VulkanUtil::DescriptorToImageLayout(descriptorUpdateInfo.state, descriptorUpdateInfo.resourceType);
        descriptorWrite.pImageInfo = &imageDescriptor;
        break;

    case RESOURCE_TYPE_BUFFER:
    case RESOURCE_TYPE_RW_BUFFER:
    case RESOURCE_TYPE_UNIFORM_BUFFER:
        bufferDescriptor.buffer = ResourceCast(descriptorUpdateInfo.buffer)->GetHandle();
        bufferDescriptor.offset = descriptorUpdateInfo.bufferOffset;
        bufferDescriptor.range = (descriptorUpdateInfo.bufferRange > 0) ? descriptorUpdateInfo.bufferRange : VK_WHOLE_SIZE;
        descriptorWrite.pBufferInfo = &bufferDescriptor;
        break;

	case RESOURCE_TYPE_RAY_TRACING:
        accelerationDescriptor.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
        accelerationDescriptor.accelerationStructureCount = 1;
        accelerationDescriptor.pAccelerationStructures = &ResourceCast(descriptorUpdateInfo.tlas)->GetHandle();
        descriptorWrite.pNext = &accelerationDescriptor;
        break;

    default:    LOG_FATAL("Unsupported resource type!");
    }

    vkUpdateDescriptorSets(Backend()->GetLogicalDevice(), 1, &descriptorWrite, 0, nullptr);

    return *this;
}

void VulkanRHIDescriptorSet::Destroy()
{
    //vkFreeDescriptorSets(Backend()->GetLogicalDevice(), Backend()->GetDescriptorPool(), 1, &handle);
}

//管线状态 ////////////////////////////////////////////////////////////////////////////////////////////////////////

VulkanRHIGraphicsPipeline::VulkanRHIGraphicsPipeline(const RHIGraphicsPipelineInfo& info, VulkanRHIBackend& backend)
	: RHIGraphicsPipeline(info)
{
    // 描述符 push constant
    std::vector<VkPushConstantRange> pushConstants;
    std::vector<VkDescriptorSetLayout> descriptorSetLayouts;
    for (const auto& pushConstant : info.rootSignature->GetInfo().GetPushConstants())
    {
        pushConstants.push_back(VulkanUtil::GetPushConstantInfo(pushConstant));
    }
    for (const auto& setInfo : ResourceCast(info.rootSignature)->GetSetInfos())
    {
        descriptorSetLayouts.push_back(setInfo.layout);
    }
    pipelineLayout = VulkanUtil::CreatePipelineLayout(backend.GetLogicalDevice(), descriptorSetLayouts, pushConstants);

    // 着色器
    std::vector<VkPipelineShaderStageCreateInfo> shaderStages;
    if (info.vertexShader)   shaderStages.push_back(ResourceCast(info.vertexShader)->GetShaderStageCreateInfo());
    if (info.geometryShader) shaderStages.push_back(ResourceCast(info.geometryShader)->GetShaderStageCreateInfo());
    if (info.fragmentShader) shaderStages.push_back(ResourceCast(info.fragmentShader)->GetShaderStageCreateInfo());

    uint32_t attachmentSize = 0;
    for (uint32_t i = 0; i < info.colorAttachmentFormats.size(); i++)
    {
        if (info.colorAttachmentFormats[i] == FORMAT_UKNOWN) break;
        attachmentSize++;
    }

    // 光栅固定管线状态
    VkPipelineVertexInputStateCreateInfo vertexInputInfo = GetInputStateCreateInfo(info.vertexInputState);
    VkPipelineInputAssemblyStateCreateInfo inputAssembly = GetPipelineInputAssemblyStateCreateInfo(info.primitiveType);
    VkPipelineViewportStateCreateInfo viewportState = GetPipelineViewportStateCreateInfo();
    VkPipelineRasterizationStateCreateInfo rasterizer = GetPipelineRasterizationStateCreateInfo(info.rasterizerState);
    VkPipelineMultisampleStateCreateInfo multisampling = GetPipelineMultisampleStateCreateInfo();
    VkPipelineColorBlendStateCreateInfo colorBlending = GetPipelineColorBlendStateCreateInfo(info.blendState, attachmentSize);
    VkPipelineDepthStencilStateCreateInfo depthStencil = GetPipelineDepthStencilStateCreateInfo(info.depthStencilState);
    VkPipelineDynamicStateCreateInfo dynamicState = GetPipelineDynamicStateCreateInfo();

    GetDynamicInputStateCreateInfo(info.vertexInputState);

    // 动态渲染所需的额外附件格式信息
	std::vector<VkFormat> colorAttachmentFormats;
    VkPipelineRenderingCreateInfo attachmentInfo = GetPipelineAttachmentsCreateInfo(colorAttachmentFormats, info.colorAttachmentFormats, info.depthStencilAttachmentFormat);

    // ★12-15 VUID刀：DGC执行集/initialPipeline要求管线携带INDIRECT_BINDABLE（VUID 11089/11059/11027族）——
    // 旗标经maintenance5的flags2 pNext载体挂全图形管线（授权性旗标=非DGC管线无害）；flags2在链上时
    // createInfo.flags字段须为0（本创建恒{}）。宿主门=maintenance5Enabled（随DGC扩展同入，设备创建侧）
    VkPipelineCreateFlags2CreateInfo flags2Info = {};
    flags2Info.sType = VK_STRUCTURE_TYPE_PIPELINE_CREATE_FLAGS_2_CREATE_INFO;

    VkGraphicsPipelineCreateInfo pipelineInfo = {};
    pipelineInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipelineInfo.pVertexInputState = &vertexInputInfo;
    pipelineInfo.pInputAssemblyState = &inputAssembly;
    pipelineInfo.pViewportState = &viewportState;
    pipelineInfo.pRasterizationState = &rasterizer;
    pipelineInfo.pMultisampleState = &multisampling;
    pipelineInfo.pDepthStencilState = &depthStencil;
    pipelineInfo.pColorBlendState = &colorBlending;
    pipelineInfo.pDynamicState = &dynamicState;
    pipelineInfo.basePipelineHandle = VK_NULL_HANDLE;
    pipelineInfo.basePipelineIndex = -1;
    pipelineInfo.stageCount = (uint32_t)shaderStages.size();
    pipelineInfo.pStages = shaderStages.data();
    pipelineInfo.layout = pipelineLayout;
    if (backend.GetMaintenance5Enabled())
    {
        flags2Info.flags = VK_PIPELINE_CREATE_2_INDIRECT_BINDABLE_BIT_EXT;
        flags2Info.pNext = &attachmentInfo;
        pipelineInfo.pNext = &flags2Info;
    }
    else
    {
        pipelineInfo.pNext = &attachmentInfo;
    }
    pipelineInfo.renderPass = nullptr;
    pipelineInfo.subpass = 0;

    if (vkCreateGraphicsPipelines(backend.GetLogicalDevice(), VK_NULL_HANDLE, 1, &pipelineInfo, VK_NULL_HANDLE, &handle) != VK_SUCCESS)
    {
        LOG_FATAL("Failed to create graphics pipeline!");
    }

    // 诊断：对象命名+可执行统计（见文件头DumpPipelineExecutableInfo）
    std::string debugName = info.vertexShader ? ResourceCast(info.vertexShader)->GetInfo().debugName : "";
    if (info.fragmentShader)
        debugName += (debugName.empty() ? "" : "+") + ResourceCast(info.fragmentShader)->GetInfo().debugName;
    VulkanUtil::SetPipelineDebugName(backend.GetLogicalDevice(), handle, debugName);
    if (backend.GetPipelineExecutableInfo())
        VulkanUtil::DumpPipelineExecutableInfo(backend.GetLogicalDevice(), handle, "graphics", debugName);
}

void VulkanRHIGraphicsPipeline::Destroy()
{
    vkDestroyPipelineLayout(Backend()->GetLogicalDevice(), pipelineLayout, nullptr);
    vkDestroyPipeline(Backend()->GetLogicalDevice(), handle, nullptr);
}

// DGC
VulkanRHIDgcExecution::VulkanRHIDgcExecution(const RHIDgcExecutionInfo& info, VulkanRHIBackend& backend)
    : RHIDgcExecution(info)
{
    VkDevice device = backend.GetLogicalDevice();

    // ————— 文法：RHI token表直译Vk（VulkanUtil::DgcTokensToVk）—————
    // 12-06规范核实：栈临时合法——host-synchronization默认契约=输入参数只在调用期间被访问，
    // pTokens及data子指针的VUID只要求"调用期间valid"，DGC规范全文无任何保留注记。
    // 栈局部=每构造独立副本，顺带消灭原共享static的并发懒建互踩窗口。
    VkIndirectCommandsExecutionSetTokenEXT execToken = {};
    VkIndirectCommandsPushConstantTokenEXT pushToken = {};
    VkIndirectCommandsIndexBufferTokenEXT ibToken = {};
    VkIndirectCommandsLayoutTokenEXT vkTokens[RHI_DGC_MAX_TOKEN_COUNT] = {};
    VulkanUtil::DgcTokensToVk(info, vkTokens, execToken, pushToken, ibToken);

    VkIndirectCommandsLayoutCreateInfoEXT layoutInfo = {VK_STRUCTURE_TYPE_INDIRECT_COMMANDS_LAYOUT_CREATE_INFO_EXT};
    layoutInfo.flags           = VK_INDIRECT_COMMANDS_LAYOUT_USAGE_UNORDERED_SEQUENCES_BIT_EXT;
    layoutInfo.shaderStages    = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    layoutInfo.indirectStride  = info.streamStride;
    layoutInfo.pipelineLayout  = ResourceCast(info.initialPipeline)->GetPipelineLayout();
    layoutInfo.tokenCount      = info.tokenCount;
    layoutInfo.pTokens         = vkTokens;
    if(vkCreateIndirectCommandsLayoutEXT(device, &layoutInfo, nullptr, &commandsLayout) != VK_SUCCESS)
        LOG_FATAL("Failed to create IndirectCommandsLayout (DGC grammar)!");

    // ————— 执行集（PIPELINES型；initial=创建当事人；容量=capacity）—————
    VkIndirectExecutionSetPipelineInfoEXT pipeInfo = {VK_STRUCTURE_TYPE_INDIRECT_EXECUTION_SET_PIPELINE_INFO_EXT};
    pipeInfo.initialPipeline  = ResourceCast(info.initialPipeline)->GetHandle();
    pipeInfo.maxPipelineCount = info.capacity;
    VkIndirectExecutionSetCreateInfoEXT execInfo = {VK_STRUCTURE_TYPE_INDIRECT_EXECUTION_SET_CREATE_INFO_EXT};
    execInfo.type               = VK_INDIRECT_EXECUTION_SET_INFO_TYPE_PIPELINES_EXT;
    execInfo.info.pPipelineInfo = &pipeInfo;
    if(vkCreateIndirectExecutionSetEXT(device, &execInfo, nullptr, &executionSet) != VK_SUCCESS)
        LOG_FATAL("Failed to create IndirectExecutionSet (DGC)!");

    // ————— preprocess（本实例恰一块；尺寸=文法+执行集+上限口径查询——三者同源锚）—————
    VkGeneratedCommandsMemoryRequirementsInfoEXT reqInfo = {VK_STRUCTURE_TYPE_GENERATED_COMMANDS_MEMORY_REQUIREMENTS_INFO_EXT};
    reqInfo.indirectCommandsLayout = commandsLayout;
    reqInfo.indirectExecutionSet   = executionSet;
    reqInfo.maxSequenceCount       = info.maxSequenceCount;
    reqInfo.maxDrawCount           = info.maxDrawCount;
    VkMemoryRequirements2 memReq = {VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2};
    vkGetGeneratedCommandsMemoryRequirementsEXT(device, &reqInfo, &memReq);
    preprocessSize   = (uint32_t)memReq.memoryRequirements.size;
    preprocessBuffer = backend.CreateBuffer({.size = memReq.memoryRequirements.size, .type = RESOURCE_TYPE_RW_BUFFER});

    printf("[DGC] execution ready: stride=%u tokens=%u cap=%u maxDraw=%u preprocessSize=%.2fMB\n",
        info.streamStride, info.tokenCount, info.maxSequenceCount, info.maxDrawCount, preprocessSize / 1048576.0);
}

// 注册管线（重注册静默跳过——在飞帧读旧下标安全；槽位号=持有者合并账本编址）
void VulkanRHIDgcExecution::UpdatePipeline(uint32_t pipelineIndex, RHIGraphicsPipelineRef pipeline)
{
    const uint64_t bit = 1ull << pipelineIndex;
    if (slotMask & bit) return;
    assert(pipelineIndex < info.capacity);      // ≤执行集容量=位图位宽
    VkWriteIndirectExecutionSetPipelineEXT write = {VK_STRUCTURE_TYPE_WRITE_INDIRECT_EXECUTION_SET_PIPELINE_EXT};
    write.index    = pipelineIndex;
    write.pipeline = ResourceCast(pipeline)->GetHandle();
    vkUpdateIndirectExecutionSetPipelineEXT(Backend()->GetLogicalDevice(), executionSet, 1, &write);
    slotMask |= bit;
}

void VulkanRHIDgcExecution::Destroy()
{
    VkDevice device = Backend()->GetLogicalDevice();
    if (commandsLayout != VK_NULL_HANDLE) vkDestroyIndirectCommandsLayoutEXT(device, commandsLayout, nullptr);
    if (executionSet != VK_NULL_HANDLE)   vkDestroyIndirectExecutionSetEXT(device, executionSet, nullptr);
    commandsLayout = VK_NULL_HANDLE;
    executionSet = VK_NULL_HANDLE;
    preprocessBuffer = nullptr;
}

void VulkanRHIGraphicsPipeline::Bind(VkCommandBuffer commandBuffer)
{
    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, handle);

    vkCmdSetVertexInputEXT(commandBuffer,   // 加了一个动态绑定，暂时只为了不报错？
        (uint32_t)dynamicBindingDescriptions.size(),
        dynamicBindingDescriptions.data(),
        (uint32_t)dynamicAttributeDescriptions.size(),
        dynamicAttributeDescriptions.data());
}

VkPipelineVertexInputStateCreateInfo VulkanRHIGraphicsPipeline::GetInputStateCreateInfo(const VertexInputStateInfo& vertexInputState) 
{
    for(const VertexElement& vertexElement : vertexInputState.vertexElements)
    {
        uint8_t binding = vertexElement.streamIndex;
        VkVertexInputAttributeDescription attributeDescription = {};
        attributeDescription.binding = binding;
        attributeDescription.location = vertexElement.attributeIndex;                                       // 对应layout location
        attributeDescription.format = VulkanUtil::RHIFormatToVkFormat(vertexElement.format);   // 属性格式
        attributeDescription.offset = vertexElement.offset;                                                 // 字段偏移
        attributeDescriptions.push_back(attributeDescription);
        
        while (bindingDescriptions.size() < vertexElement.streamIndex + 1) bindingDescriptions.push_back({});   // 下三项对所有同binding的vertexElement应该全部一致
        bindingDescriptions[binding].binding = binding;
        bindingDescriptions[binding].stride = vertexElement.stride;                                                                             //步长
        bindingDescriptions[binding].inputRate = vertexElement.useInstanceIndex ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX;  //输入速率，逐顶点/逐实例
    }

    VkPipelineVertexInputStateCreateInfo vertexInputInfo = {};
    vertexInputInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertexInputInfo.vertexBindingDescriptionCount = (uint32_t)bindingDescriptions.size();
    vertexInputInfo.pVertexBindingDescriptions = bindingDescriptions.data();
    vertexInputInfo.vertexAttributeDescriptionCount = (uint32_t)attributeDescriptions.size();
    vertexInputInfo.pVertexAttributeDescriptions = attributeDescriptions.data();

    return vertexInputInfo;
}

VkPipelineInputAssemblyStateCreateInfo VulkanRHIGraphicsPipeline::GetPipelineInputAssemblyStateCreateInfo(const PrimitiveType& primitiveType) 
{
    // 输入Assembly信息
    VkPipelineInputAssemblyStateCreateInfo inputAssembly = {};
    inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    inputAssembly.topology = VulkanUtil::PrimitiveTypeToVk(primitiveType);      // 图元拓扑
    inputAssembly.primitiveRestartEnable = VK_FALSE;                            // 设为true，可以通过0xFFFF或者0xFFFFFFFF为特殊索引，分解_STRIP拓扑下的结构
    inputAssembly.flags = 0;

    return inputAssembly;
}

VkPipelineViewportStateCreateInfo VulkanRHIGraphicsPipeline::GetPipelineViewportStateCreateInfo() 
{
    // 视窗信息
    // VkViewport viewport = {};
    // viewport.x = 0.0f;
    // viewport.y = 0.0f;
    // viewport.width = (float)extent.width;
    // viewport.height = (float)extent.height;
    // viewport.minDepth = 0.0f;
    // viewport.maxDepth = 1.0f;

    // 裁剪矩形信息
    // VkRect2D scissor = {};
    // scissor.offset = { 0, 0 };
    // scissor.extent = extent;

    // 使用dynamic 不在这里创建
    VkPipelineViewportStateCreateInfo viewportState = {};
    viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewportState.viewportCount = 1;
    viewportState.pViewports = nullptr;
    viewportState.scissorCount = 1;
    viewportState.pScissors = nullptr;
    viewportState.flags = 0;

    return viewportState;
}

VkPipelineRasterizationStateCreateInfo VulkanRHIGraphicsPipeline::GetPipelineRasterizationStateCreateInfo(const RHIRasterizerStateInfo& rasterizerState) 
{
    // 光栅化信息
    VkPipelineRasterizationStateCreateInfo rasterizer = {};
    rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterizer.depthClampEnable = rasterizerState.depthClipMode == DEPTH_CLAMP ? VK_TRUE : VK_FALSE;            //对于超过远近裁剪平面的处理
    rasterizer.rasterizerDiscardEnable = VK_FALSE;                                                              //禁止图元传输
    rasterizer.polygonMode = VulkanUtil::FillModeToVk(rasterizerState.fillMode);                       //多边形的填充模式  
    rasterizer.lineWidth = 1.0f;                                                                                //填充模式为线框时的线宽度  
    rasterizer.cullMode = VulkanUtil::CullModeToVk(rasterizerState.cullMode);                          //裁剪模式
    rasterizer.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;                                                     //面手性

    // rasterizer.depthBiasEnable = (  rasterizerState.depthBias > 0.0f || 
    //                                 rasterizerState.slopeScaleDepthBias > 0.0f) ? VK_TRUE : VK_FALSE;        //深度缓冲的bias
    rasterizer.depthBiasEnable = VK_TRUE;                                                                       //动态设置
    rasterizer.depthBiasConstantFactor = rasterizerState.depthBias; 
    rasterizer.depthBiasClamp = 0.0f; 
    rasterizer.depthBiasSlopeFactor = rasterizerState.slopeScaleDepthBias; 
    rasterizer.flags = 0;

    return rasterizer;
}

VkPipelineMultisampleStateCreateInfo VulkanRHIGraphicsPipeline::GetPipelineMultisampleStateCreateInfo() 
{
    // 多重采样信息
    VkPipelineMultisampleStateCreateInfo multisampling = {};
    multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisampling.sampleShadingEnable = VK_FALSE;
    multisampling.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;     // TODO 之后再支持
    multisampling.minSampleShading = 1.0f; 
    multisampling.pSampleMask = nullptr;
    multisampling.alphaToCoverageEnable = VK_FALSE; 
    multisampling.alphaToOneEnable = VK_FALSE; 
    multisampling.flags = 0;

    return multisampling;
}

VkPipelineColorBlendStateCreateInfo VulkanRHIGraphicsPipeline::GetPipelineColorBlendStateCreateInfo(const RHIBlendStateInfo& blendState, uint32_t size) 
{
    //混合信息
    for(uint32_t i = 0; i < size; i++)
    {
        auto& attachment = blendState.renderTargets[i];

        VkPipelineColorBlendAttachmentState attachmentState = {};
        attachmentState.blendEnable         = attachment.enable;
        attachmentState.colorBlendOp        = VulkanUtil::BlendOpToVk(attachment.colorBlendOp);
        attachmentState.srcColorBlendFactor = VulkanUtil::BlendFactorToVk(attachment.colorSrcBlend);
        attachmentState.dstColorBlendFactor = VulkanUtil::BlendFactorToVk(attachment.colorDstBlend);
        attachmentState.alphaBlendOp        = VulkanUtil::BlendOpToVk(attachment.alphaBlendOp);
        attachmentState.srcAlphaBlendFactor = VulkanUtil::BlendFactorToVk(attachment.alphaSrcBlend);
        attachmentState.dstAlphaBlendFactor = VulkanUtil::BlendFactorToVk(attachment.alphaDstBlend);
        attachmentState.colorWriteMask      = VulkanUtil::ColorWriteMaskToVk(attachment.colorWriteMask);
        
        blendStates.push_back(attachmentState);
    }
    
    VkPipelineColorBlendStateCreateInfo colorBlending = {};
    colorBlending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    colorBlending.logicOpEnable = VK_FALSE;
    colorBlending.logicOp = VK_LOGIC_OP_COPY; 
    colorBlending.attachmentCount = (uint32_t)blendStates.size();
    colorBlending.pAttachments = blendStates.data();
    colorBlending.blendConstants[0] = 0.0f; 
    colorBlending.blendConstants[1] = 0.0f; 
    colorBlending.blendConstants[2] = 0.0f; 
    colorBlending.blendConstants[3] = 0.0f; 

    return colorBlending;
}

VkPipelineDepthStencilStateCreateInfo VulkanRHIGraphicsPipeline::GetPipelineDepthStencilStateCreateInfo(const RHIDepthStencilStateInfo& depthStencilState) 
{ 
    //深度/模板缓冲信息
    VkPipelineDepthStencilStateCreateInfo depthStencil{};
    depthStencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depthStencil.depthTestEnable = depthStencilState.enableDepthTest;                                               //深度测试
    depthStencil.depthWriteEnable = depthStencilState.enableDepthWrite;                                             //深度写入
    depthStencil.depthCompareOp = VulkanUtil::CompareFunctionToVk(depthStencilState.depthTest);    //深度比较方式
    depthStencil.depthBoundsTestEnable = VK_FALSE;              //边界检测
    depthStencil.minDepthBounds = 0.0f;
    depthStencil.maxDepthBounds = 1.0f; 

    depthStencil.stencilTestEnable = VK_FALSE;                  //模板测试
    depthStencil.front = {}; 
    depthStencil.back = {}; 

    return depthStencil;
}

VkPipelineDynamicStateCreateInfo VulkanRHIGraphicsPipeline::GetPipelineDynamicStateCreateInfo() 
{
    VkPipelineDynamicStateCreateInfo dynamicState = {};
    dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamicState.dynamicStateCount = (uint32_t)dynamicStates.size();
    dynamicState.pDynamicStates = dynamicStates.data();

    return dynamicState;
}

void VulkanRHIGraphicsPipeline::GetDynamicInputStateCreateInfo(const VertexInputStateInfo& vertexInputState)
{
    // 跟静态的声明基本一样，但是填充的结构体不一样
    for(const VertexElement& vertexElement : vertexInputState.vertexElements)
    {
        uint8_t binding = vertexElement.streamIndex;
        VkVertexInputAttributeDescription2EXT dynamicAttributeDescription = {};
        dynamicAttributeDescription.sType = VK_STRUCTURE_TYPE_VERTEX_INPUT_ATTRIBUTE_DESCRIPTION_2_EXT;
        dynamicAttributeDescription.binding = binding;
        dynamicAttributeDescription.location = vertexElement.attributeIndex;                                       
        dynamicAttributeDescription.format = VulkanUtil::RHIFormatToVkFormat(vertexElement.format);   
        dynamicAttributeDescription.offset = vertexElement.offset;                                                 
        dynamicAttributeDescriptions.push_back(dynamicAttributeDescription);
        
        while (dynamicBindingDescriptions.size() < vertexElement.streamIndex + 1) dynamicBindingDescriptions.push_back({});   
        dynamicBindingDescriptions[binding].sType = VK_STRUCTURE_TYPE_VERTEX_INPUT_BINDING_DESCRIPTION_2_EXT;
        dynamicBindingDescriptions[binding].binding = binding;
        dynamicBindingDescriptions[binding].stride = vertexElement.stride;                                                                            
        dynamicBindingDescriptions[binding].divisor = 1;    // 这是啥？
        dynamicBindingDescriptions[binding].inputRate = vertexElement.useInstanceIndex ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX;  
    }
}

VkPipelineRenderingCreateInfo VulkanRHIGraphicsPipeline::GetPipelineAttachmentsCreateInfo(std::vector<VkFormat>& colorAttachmentFormatsVK, const std::array<RHIFormat, MAX_RENDER_TARGETS>& colorAttachmentFormats, RHIFormat depthStencilAttachmentFormat)
{
    VkPipelineRenderingCreateInfo attachmentInfo = {};
    attachmentInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;

    for (const RHIFormat& format : colorAttachmentFormats)
    {
        if (format == FORMAT_UKNOWN) break;
        colorAttachmentFormatsVK.push_back(VulkanUtil::RHIFormatToVkFormat(format));
    }

    attachmentInfo.colorAttachmentCount = (uint32_t)colorAttachmentFormatsVK.size();
    attachmentInfo.pColorAttachmentFormats = colorAttachmentFormatsVK.data();

    if (depthStencilAttachmentFormat != FORMAT_UKNOWN)
    {
        VkFormat vkFormat = VulkanUtil::RHIFormatToVkFormat(depthStencilAttachmentFormat);
        attachmentInfo.depthAttachmentFormat = vkFormat;
        attachmentInfo.stencilAttachmentFormat = IsStencilFormat(depthStencilAttachmentFormat) ? vkFormat : VK_FORMAT_UNDEFINED;
    }

    return attachmentInfo;
}

//VkPipelineRenderingCreateInfo VulkanRHIGraphicsPipeline::GetPipelineAttachmentsCreateInfo(const std::array<RHIFormat,MAX_RENDER_TARGETS>& colorAttachmentFormats, RHIFormat depthStencilAttachmentFormat)
//{
//    VkPipelineRenderingCreateInfo attachmentInfo = {};
//    attachmentInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
//
//	std::vector<VkFormat> colorAttachmentFormatsVK;
//	for (const RHIFormat& format : colorAttachmentFormats)
//	{
//		if (format == FORMAT_UKNOWN) break;
//		colorAttachmentFormatsVK.push_back(VulkanUtil::RHIFormatToVkFormat(format));
//	}
//
//    attachmentInfo.colorAttachmentCount = (uint32_t)colorAttachmentFormatsVK.size();
//    attachmentInfo.pColorAttachmentFormats = colorAttachmentFormatsVK.data();
//
//	if (depthStencilAttachmentFormat != FORMAT_UKNOWN)
//	{
//		attachmentInfo.depthAttachmentFormat = VulkanUtil::RHIFormatToVkFormat(depthStencilAttachmentFormat);
//		attachmentInfo.stencilAttachmentFormat = VulkanUtil::RHIFormatToVkFormat(depthStencilAttachmentFormat);
//	}
//
//	return attachmentInfo;
//}

VulkanRHIComputePipeline::VulkanRHIComputePipeline(const RHIComputePipelineInfo& info, VulkanRHIBackend& backend)
: RHIComputePipeline(info)
{
    // 描述符 push constant
    std::vector<VkPushConstantRange> pushConstants;
    std::vector<VkDescriptorSetLayout> descriptorSetLayouts;
    for(const auto& pushConstant : info.rootSignature->GetInfo().GetPushConstants())
    {
        pushConstants.push_back(VulkanUtil::GetPushConstantInfo(pushConstant));
    }
    for(const auto& setInfo : ResourceCast(info.rootSignature)->GetSetInfos())
    {
        descriptorSetLayouts.push_back(setInfo.layout);
    }
    pipelineLayout = VulkanUtil::CreatePipelineLayout(backend.GetLogicalDevice(), descriptorSetLayouts, pushConstants);

    // 着色器
    VkPipelineShaderStageCreateInfo shaderStage = ResourceCast(info.computeShader)->GetShaderStageCreateInfo();



    VkComputePipelineCreateInfo pipelineInfo = {};
    pipelineInfo.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    pipelineInfo.basePipelineHandle = VK_NULL_HANDLE;
    pipelineInfo.basePipelineIndex = -1;
    pipelineInfo.stage = shaderStage;
    pipelineInfo.layout = pipelineLayout;
    
    if (vkCreateComputePipelines(backend.GetLogicalDevice(), VK_NULL_HANDLE, 1, &pipelineInfo, VK_NULL_HANDLE, &handle) != VK_SUCCESS)
    {
        LOG_FATAL("Failed to create compute pipeline!");
    }

    // 诊断：对象命名+可执行统计；localSize来自spv反射（占用率=寄存器数×线程组的联合约束）
    const std::string debugName = ResourceCast(info.computeShader)->GetInfo().debugName;
    const ShaderReflectInfo& reflect = info.computeShader->GetReflectInfo();
    VulkanUtil::SetPipelineDebugName(backend.GetLogicalDevice(), handle, debugName);
    if (backend.GetPipelineExecutableInfo())
        VulkanUtil::DumpPipelineExecutableInfo(backend.GetLogicalDevice(), handle, "compute", debugName,
            "wg=" + std::to_string(reflect.localSizeX) + "x" + std::to_string(reflect.localSizeY) + "x" + std::to_string(reflect.localSizeZ));
}

void VulkanRHIComputePipeline::Bind(VkCommandBuffer commandBuffer)
{
    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, handle);
}

void VulkanRHIComputePipeline::Destroy()
{
    vkDestroyPipelineLayout(Backend()->GetLogicalDevice(), pipelineLayout, nullptr);
    vkDestroyPipeline(Backend()->GetLogicalDevice(), handle, nullptr); 
}

VulkanRHIRayTracingPipeline::VulkanRHIRayTracingPipeline(const RHIRayTracingPipelineInfo& info, VulkanRHIBackend& backend)
: RHIRayTracingPipeline(info)
{
    // 描述符 push constant
    std::vector<VkPushConstantRange> pushConstants;
    std::vector<VkDescriptorSetLayout> descriptorSetLayouts;
    for(const auto& pushConstant : info.rootSignature->GetInfo().GetPushConstants())
    {
        pushConstants.push_back(VulkanUtil::GetPushConstantInfo(pushConstant));
    }
    for(const auto& setInfo : ResourceCast(info.rootSignature)->GetSetInfos())
    {
        descriptorSetLayouts.push_back(setInfo.layout);
    }
    pipelineLayout = VulkanUtil::CreatePipelineLayout(backend.GetLogicalDevice(), descriptorSetLayouts, pushConstants);

    // 着色器，用SBT描述

    VkRayTracingPipelineCreateInfoKHR pipelineInfo = {};
    pipelineInfo.sType = VK_STRUCTURE_TYPE_RAY_TRACING_PIPELINE_CREATE_INFO_KHR;
    pipelineInfo.basePipelineHandle             = VK_NULL_HANDLE;
    pipelineInfo.basePipelineIndex              = -1;
    pipelineInfo.maxPipelineRayRecursionDepth   = 1;	//光线最多的弹射次数
    pipelineInfo.layout                         = pipelineLayout;
    pipelineInfo.stageCount	                    = (uint32_t)ResourceCast(info.shaderBindingTable)->GetStages().size();
    pipelineInfo.pStages                        = ResourceCast(info.shaderBindingTable)->GetStages().data();
    pipelineInfo.groupCount	                    = (uint32_t)ResourceCast(info.shaderBindingTable)->GetGroups().size();
    pipelineInfo.pGroups                        = ResourceCast(info.shaderBindingTable)->GetGroups().data();
    
    if (vkCreateRayTracingPipelinesKHR(backend.GetLogicalDevice(), VK_NULL_HANDLE, VK_NULL_HANDLE, 1, &pipelineInfo, VK_NULL_HANDLE, &handle) != VK_SUCCESS)
    {
        LOG_FATAL("Failed to create compute pipeline!");
    }

    // 诊断：对象命名+可执行统计（名沿用绑定表首个raygen shader）
    const std::string debugName = ResourceCast(info.shaderBindingTable)->GetDebugName();
    VulkanUtil::SetPipelineDebugName(backend.GetLogicalDevice(), handle, debugName);
    if (backend.GetPipelineExecutableInfo())
        VulkanUtil::DumpPipelineExecutableInfo(backend.GetLogicalDevice(), handle, "ray_tracing", debugName);

    // 处理SBT句柄
    BuildShaderGroupHandle();
}

uint32_t Align(uint32_t value, uint32_t alignment)
{
    return (value + alignment - 1) & ~(alignment - 1);
}

void VulkanRHIRayTracingPipeline::BuildShaderGroupHandle()
{
    uint32_t rayGenGroupSize    = ResourceCast(info.shaderBindingTable)->GetRayGenGroupSize();
    uint32_t hitGroupSize       = ResourceCast(info.shaderBindingTable)->GetHitGroupSize();
    uint32_t rayMissGroupSize   = ResourceCast(info.shaderBindingTable)->GetRayMissGroupSize();
    uint32_t groupSize          = ResourceCast(info.shaderBindingTable)->GetGroups().size();

    // v2SBT record扩张——record=句柄+payload两段；铺的是buffer记录，pipeline组数不变
    //（4096个pipeline组实跑驱动挂死教训：句柄复制/memset都在buffer层完成）
    const RHIShaderBindingTableInfo& sbtInfo = ResourceCast(info.shaderBindingTable)->GetInfo();
    hitRecordCount        = std::max(hitGroupSize, sbtInfo.hitRecordCount);
    hitRecordPayloadSize  = sbtInfo.hitRecordPayloadSize;

    // 0. 初始化有关内存偏移和对齐的信息
    VkPhysicalDeviceRayTracingPipelinePropertiesKHR rayTracingPipelineProperties = Backend()->GetRayTracingPipelineProperties();
    uint32_t handleSize = rayTracingPipelineProperties.shaderGroupHandleSize;
    uint32_t handleSizeAligned = Align(rayTracingPipelineProperties.shaderGroupHandleSize, rayTracingPipelineProperties.shaderGroupHandleAlignment);
    {
        // record步长：payload>0时=句柄+payload上取整到handleSize倍数（VU：hit区stride须为shaderGroupHandleSize倍数），
        // 再兜底对齐shaderGroupHandleAlignment；payload紧跟句柄之后
        hitRecordStride       = handleSizeAligned;
        hitRecordHandleOffset = handleSizeAligned;
        if(hitRecordPayloadSize > 0)
        {
            uint32_t raw = handleSizeAligned + hitRecordPayloadSize;
            hitRecordStride = ((raw + handleSize - 1) / handleSize) * handleSize;
            hitRecordStride = Align(hitRecordStride, rayTracingPipelineProperties.shaderGroupHandleAlignment);
        }

        // 每个handle按照shaderGroupHandleSize对齐；
        // 每个table按照shaderGroupBaseAlignment对齐
        raygenRegion.deviceAddress = 0;
        raygenRegion.stride = Align(rayGenGroupSize * handleSizeAligned, rayTracingPipelineProperties.shaderGroupBaseAlignment);	//对于pRayGenShaderBindingTable，步长和大小要一致？
        raygenRegion.size = Align(rayGenGroupSize * handleSizeAligned, rayTracingPipelineProperties.shaderGroupBaseAlignment);

        missRegion.deviceAddress = raygenRegion.size;
        missRegion.stride = handleSizeAligned;
        missRegion.size = Align(rayMissGroupSize * handleSizeAligned, rayTracingPipelineProperties.shaderGroupBaseAlignment);;

        hitRegion.deviceAddress = raygenRegion.size + missRegion.size;
        hitRegion.stride = hitRecordStride;
        hitRegion.size = Align(hitRecordCount * hitRecordStride, rayTracingPipelineProperties.shaderGroupBaseAlignment);;
    }


    // 1. 获取ShaderGroup的句柄信息，在绘制时需要使用
    std::vector<uint8_t> shaderHandleStorage;
    {
        uint32_t sbtSize = groupSize * handleSize;

        shaderHandleStorage = std::vector<uint8_t>(sbtSize);
        vkGetRayTracingShaderGroupHandlesKHR(Backend()->GetLogicalDevice(), handle, 0, groupSize, sbtSize, shaderHandleStorage.data());
    }


    // 2. 创建buffer保存句柄信息
    {
        uint32_t totalSize = raygenRegion.size + missRegion.size + hitRegion.size;

        shaderGroupHandleBuffer = Backend()->CreateBuffer({
            .size = totalSize,
            .memoryUsage = MEMORY_USAGE_CPU_TO_GPU,
            .type = RESOURCE_TYPE_RAY_TRACING,
            .creationFlag = BUFFER_CREATION_PERSISTENT_MAP});      // v2payload区需每帧写入（manager收集后喂数）
        uint64_t address = VulkanUtil::GetBufferDeviceAddress(ResourceCast(shaderGroupHandleBuffer)->GetHandle(), Backend()->GetLogicalDevice());
        raygenRegion.deviceAddress	+= address;
        missRegion.deviceAddress	+= address;
        hitRegion.deviceAddress		+= address;

        // v2全buffer先0xFF填充——payload区0xFFFFFFFF=哨兵语义（未被manager喂数的record
        // 一律按哨兵处理=legacy分流，首帧收集前的空窗期RT命中也不至于读野数据）
        memset(shaderGroupHandleBuffer->Map(), 0xFF, totalSize);

        uint32_t handleIndex = 0;

        // 把获取到的句柄信息按内存对齐拷贝到buffer内
        for (int i = 0; i < rayGenGroupSize; i++)
        {
            memcpy((uint8_t*)shaderGroupHandleBuffer->Map() + (0 + (i * raygenRegion.stride)),
                shaderHandleStorage.data() + (handleIndex++ * handleSize),
                handleSize);
        }

        for (int i = 0; i < rayMissGroupSize; i++)
        {
            memcpy((uint8_t*)shaderGroupHandleBuffer->Map() + (raygenRegion.size + (i * missRegion.stride)),
                shaderHandleStorage.data() + (handleIndex++ * handleSize),
                handleSize);
        }

        // v2hit区按record数铺——record i装第(i % hitGroupSize)组的句柄（同柄铺满，
        // 命中索引=基行+geometryIndex任意组合都落在本区内且执行同一hit shader）
        for (uint32_t i = 0; i < hitRecordCount; i++)
        {
            memcpy((uint8_t*)shaderGroupHandleBuffer->Map() + (raygenRegion.size + missRegion.size + (i * hitRegion.stride)),
                shaderHandleStorage.data() + ((handleIndex + (i % hitGroupSize)) * handleSize),
                handleSize);
        }
    }
}

void VulkanRHIRayTracingPipeline::UpdateHitRecordPayload(const void* data, uint32_t recordCount)
{
    // v2record payload写入——data=recordCount条payloadSize紧密排布的行数据，
    // 逐record散射到hit区每条record的句柄之后（payloadSize=0的纯句柄管线为no-op）
    if(hitRecordPayloadSize == 0 || recordCount == 0) return;
    recordCount = std::min(recordCount, hitRecordCount);

    uint8_t* hitBase = (uint8_t*)shaderGroupHandleBuffer->Map() + raygenRegion.size + missRegion.size;
    const uint8_t* src = (const uint8_t*)data;
    for(uint32_t i = 0; i < recordCount; i++)
        memcpy(hitBase + i * hitRecordStride + hitRecordHandleOffset, src + i * hitRecordPayloadSize, hitRecordPayloadSize);
}

void VulkanRHIRayTracingPipeline::Bind(VkCommandBuffer commandBuffer)
{
    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR, handle);
}

void VulkanRHIRayTracingPipeline::Destroy()
{
    vkDestroyPipelineLayout(Backend()->GetLogicalDevice(), pipelineLayout, nullptr);
    vkDestroyPipeline(Backend()->GetLogicalDevice(), handle, nullptr); 
}

//同步 ////////////////////////////////////////////////////////////////////////////////////////////////////////

VulkanRHIFence::VulkanRHIFence(bool signaled, VulkanRHIBackend& backend)
{
    VkFenceCreateInfo fenceInfo{};
    fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fenceInfo.flags = signaled ? VK_FENCE_CREATE_SIGNALED_BIT : 0;  

    vkCreateFence(backend.GetLogicalDevice(), &fenceInfo, nullptr, &handle);
}

void VulkanRHIFence::Wait()
{
    vkWaitForFences(Backend()->GetLogicalDevice(), 1, &handle, VK_TRUE, UINT64_MAX);    //TODO 设置超时时间
    vkResetFences(Backend()->GetLogicalDevice(), 1, &handle);
}

void VulkanRHIFence::Destroy()
{
    vkDestroyFence(Backend()->GetLogicalDevice(), handle, nullptr);
}

VulkanRHISemaphore::VulkanRHISemaphore(VulkanRHIBackend& backend, bool isTimeline, uint64_t initialValue)
	:isTimeline(isTimeline)
{

	VkSemaphoreTypeCreateInfo typeInfo{};
	typeInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO;
    typeInfo.semaphoreType = isTimeline ? VK_SEMAPHORE_TYPE_TIMELINE : VK_SEMAPHORE_TYPE_BINARY;

    if (isTimeline)
        typeInfo.initialValue = initialValue;

    VkSemaphoreCreateInfo semaphoreInfo{};
    semaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    semaphoreInfo.pNext = &typeInfo;

    vkCreateSemaphore(backend.GetLogicalDevice(), &semaphoreInfo, nullptr, &handle);
}

void VulkanRHISemaphore::Destroy()
{
    vkDestroySemaphore(Backend()->GetLogicalDevice(), handle, nullptr);
}

