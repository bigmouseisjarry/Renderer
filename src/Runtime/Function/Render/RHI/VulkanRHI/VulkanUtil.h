#pragma once

#include "Function/Render/RHI/RHI.h"
#include "Core/Log/Log.h"
#include "Function/Render/RHI/RHIStructs.h"
#include "VulkanRHIResource.h"

#include "Function/Global/Definations.h"
#include <SDL3/SDL_vulkan.h>

#include <spirv_reflect.h>
#include <volk.h>
#include <vma.h>
#include <cstdint>
#include <string>
#include <vector>
#include <iostream>


#define Backend() static_pointer_cast<VulkanRHIBackend>(RHIBackend::Get()).get()

static const char* TARGET_DEVICES[] = {
    "NVIDIA",
    "AMD"
};

static const std::vector<const char*> INSTANCE_LAYERS = {   // 11-25改vector：Nsight抓帧临时撤层后MSVC不吃零长C数组
    // crash_diagnostic层曾用于刀0取证
    // 引擎侧已留NV检查点常驻：PushEvent打点+Fence::Wait失败倾倒，见VulkanRHI.cpp/VulkanRHIResource.cpp)
    "VK_LAYER_KHRONOS_validation",     // 12-14 TDR案取证：临时挂回（GPU-AV前置依赖，案毕还原）

    //"VK_LAYER_RENDERDOC_Capture",
};

static const std::vector<VkValidationFeatureEnableEXT> ENABLED_VALIDATION_FEATURES = {  // 需要时再启用，对帧数影响大
    // ★12-15异步竞争验收配方：syncval启用（跨队列WAR/竞态=异步竞争的靶心）+ core默认全开；
    // TDR案取证残留（GPU_ASSISTED+DISABLE_ALL）案毕还原（本结构非空=不会压settings文件enables）
    VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT,
};
static const std::vector<VkValidationFeatureDisableEXT> DISABLED_VALIDATION_FEATURES = {
};

static const char* INSTANCE_EXTENTIONS[] = {
    VK_EXT_DEBUG_UTILS_EXTENSION_NAME,
};

static const char* INSTANCE_VALIDATION_EXTENTIONS[] = {
    VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME
};

static const char* DEVICE_EXTENTIONS[] = {
    VK_KHR_SWAPCHAIN_EXTENSION_NAME,
    //VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME,
    //VK_EXT_DESCRIPTOR_INDEXING_EXTENSION_NAME,
    VK_EXT_VERTEX_INPUT_DYNAMIC_STATE_EXTENSION_NAME,
	//VK_KHR_MULTIVIEW_EXTENSION_NAME,
};

static const char* RAY_TRACING_DEVICE_EXTENTIONS[] = {
    // Ray tracing related extensions required
    VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME,
    VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME,
    VK_KHR_RAY_QUERY_EXTENSION_NAME,

    // Required by VK_KHR_acceleration_structure   
    VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME,

    // Required for VK_KHR_ray_tracing_pipeline
    VK_KHR_SPIRV_1_4_EXTENSION_NAME,

    // Required by VK_KHR_spirv_1_4
    VK_KHR_SHADER_FLOAT_CONTROLS_EXTENSION_NAME,
};

static const char* PIPELINE_EXECUTABLE_DEVICE_EXTENTIONS[] = {
    VK_KHR_PIPELINE_EXECUTABLE_PROPERTIES_EXTENSION_NAME,
};

static const std::vector<const char*> DEVICE_LAYERS = {
    "VK_LAYER_KHRONOS_validation",   // ★Nsight路线已死，
};

// mesh shader扩展：push constants的stageFlags由SHADER_FREQUENCY_GRAPHICS/ALL生成（含MESH位），
// 未启用扩展时验证层报vkCmdPushConstants/VkPushConstantRange-stageFlags-parameter。
// 仅启用扩展、不链任何feature（meshShader等默认false）——对现有管线零行为影响
static const char* MESH_SHADER_DEVICE_EXTENTIONS[] = {
    VK_EXT_MESH_SHADER_EXTENSION_NAME,
};

// 设备生成命令扩展（enable-if-supported，同mesh shader姿势）。
// feature（VkPhysicalDeviceDeviceGeneratedCommandsFeaturesEXT）在CreateLogicalDevice特性链条件挂入；
// volk 369版已含全部分发表（静态lib无符号，volk运行时解析——A1墙已解）
static const char* DGC_DEVICE_EXTENTIONS[] = {
    VK_EXT_DEVICE_GENERATED_COMMANDS_EXTENSION_NAME,
};

// NV cluster acceleration structure（volk 274无此扩展名宏，字面量直写；
// 与mesh shader同款enable-if-supported——仅RT开启且设备枚举表含它才启用）。
// feature（VkPhysicalDeviceClusterAccelerationStructureFeaturesNV）在CreateLogicalDevice特性链条件挂入
static const char* NV_CLUSTER_ACCELERATION_DEVICE_EXTENTIONS[] = {
    "VK_NV_cluster_acceleration_structure",
};

static const float QUEUE_PRIORITIES[] = {   //TODO没做排序
    1.f, 1.f, 1.f, 1.f, 1.f, 
    1.f, 1.f, 1.f, 1.f, 1.f, 
    1.f, 1.f, 1.f, 1.f, 1.f,
};

class VulkanUtil
{
public:
    static VkDebugUtilsMessengerCreateInfoEXT GetDebugMessengerCreateInfo()
    {
        VkDebugUtilsMessengerCreateInfoEXT debugCreateInfo = {};
        debugCreateInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
        debugCreateInfo.messageSeverity =   VK_DEBUG_UTILS_MESSAGE_SEVERITY_VERBOSE_BIT_EXT | 
                                            VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | 
                                            VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
        debugCreateInfo.messageType =   VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | 
                                        VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | 
                                        VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
        //debugCreateInfo.pfnUserCallback = (PFN_vkDebugUtilsMessengerCallbackEXT)DebugCallback;
        
        debugCreateInfo.pfnUserCallback = 
        [](VkDebugUtilsMessageSeverityFlagBitsEXT messageSeverity,
            VkDebugUtilsMessageTypeFlagsEXT messageType,
            const VkDebugUtilsMessengerCallbackDataEXT* pCallbackData,
            void* pUserData) -> VkBool32
        {
            std::cerr << "validation layer: " << pCallbackData->pMessage << std::endl;

            return VK_FALSE;
        };

        return debugCreateInfo;
    }

    // GPU-AV配套：必须关core检查（同开=very slow+GPU-AV internal error）
    static VkValidationFeaturesEXT GetValidationFeatureCreateInfo()
    {
        VkValidationFeaturesEXT validationFeaturesExt = {};
        validationFeaturesExt.sType = VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT;
        validationFeaturesExt.pEnabledValidationFeatures = ENABLED_VALIDATION_FEATURES.data();
        validationFeaturesExt.enabledValidationFeatureCount = ENABLED_VALIDATION_FEATURES.size();
        validationFeaturesExt.pDisabledValidationFeatures = DISABLED_VALIDATION_FEATURES.data();
        validationFeaturesExt.disabledValidationFeatureCount = DISABLED_VALIDATION_FEATURES.size();
        return validationFeaturesExt;
    }

    static std::vector<const char*> GetRequiredInstanceExtensions(bool debug) 
    {
        std::vector<const char*> extensions;

        //// GLFW扩展依赖
        //unsigned int glfwExtensionCount = 0;
        //const char** glfwExtensions;
        //glfwExtensions = glfwGetRequiredInstanceExtensions(&glfwExtensionCount);

        //for (unsigned int i = 0; i < glfwExtensionCount; i++) {
        //    extensions.push_back(glfwExtensions[i]);
        //}

		// SDL扩展依赖
		unsigned int sdlExtensionCount = 0;
        const char* const* sdlExtensions;
        sdlExtensions = SDL_Vulkan_GetInstanceExtensions(&sdlExtensionCount);

        for(unsigned int i = 0; i < sdlExtensionCount; i++) {
            extensions.push_back(sdlExtensions[i]);
        }

        // 其他扩展
        for(auto extention : INSTANCE_EXTENTIONS)  extensions.push_back(extention);
        if(debug) for(auto extention : INSTANCE_VALIDATION_EXTENTIONS)  extensions.push_back(extention);

        return extensions;
    }

    static std::string QueueFlagsToString(VkQueueFlags queueFlags)
    {
        std::string str = "";
        if(queueFlags & VK_QUEUE_GRAPHICS_BIT)          str.append("VK_QUEUE_GRAPHICS_BIT ");
        if(queueFlags & VK_QUEUE_COMPUTE_BIT)           str.append("VK_QUEUE_COMPUTE_BIT ");
        if(queueFlags & VK_QUEUE_TRANSFER_BIT)          str.append("VK_QUEUE_TRANSFER_BIT ");
        if(queueFlags & VK_QUEUE_SPARSE_BINDING_BIT)    str.append("VK_QUEUE_SPARSE_BINDING_BIT ");
        if(queueFlags & VK_QUEUE_PROTECTED_BIT)         str.append("VK_QUEUE_PROTECTED_BIT ");
        if(queueFlags & VK_QUEUE_VIDEO_DECODE_BIT_KHR)  str.append("VK_QUEUE_VIDEO_DECODE_BIT_KHR ");
        if(queueFlags & VK_QUEUE_OPTICAL_FLOW_BIT_NV)   str.append("VK_QUEUE_OPTICAL_FLOW_BIT_NV ");

        return  str;
    }

    // 资源debug命名单一入口（Nsight Memory View身份自报；无调试器attached=无害直通）
    static void SetDebugObjectName(VkDevice device, VkObjectType type, uint64_t handle, const char* name)
    {
        if(name == nullptr || name[0] == '\0') return;
        VkDebugUtilsObjectNameInfoEXT info = {};
        info.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT;
        info.objectType = type;
        info.objectHandle = handle;
        info.pObjectName = name;
        vkSetDebugUtilsObjectNameEXT(device, &info);
    }

    static const char* MemoryUsageToTag(MemoryUsage usage)
    {
        switch(usage)
        {
            case MEMORY_USAGE_GPU_ONLY:    return "GpuOnly";
            case MEMORY_USAGE_CPU_ONLY:    return "CpuOnly";
            case MEMORY_USAGE_CPU_TO_GPU:  return "CpuToGpu";
            case MEMORY_USAGE_GPU_TO_CPU:  return "GpuToCpu";
            default:                       return "Unknown";
        }
    }

    static std::string ResourceTypeToTag(ResourceType type)
    {
        std::string s;
        auto add = [&s](const char* t){ if(!s.empty()) s += "|"; s += t; };
        if(type & RESOURCE_TYPE_RW_BUFFER)        add("RW");
        if(type & RESOURCE_TYPE_UNIFORM_BUFFER)   add("UB");
        if(type & RESOURCE_TYPE_VERTEX_BUFFER)    add("VB");
        if(type & RESOURCE_TYPE_INDEX_BUFFER)     add("IB");
        if(type & RESOURCE_TYPE_INDIRECT_BUFFER)  add("Ind");
        if(type & RESOURCE_TYPE_TEXEL_BUFFER)     add("Texel");
        if(type & RESOURCE_TYPE_RAY_TRACING)      add("RT");
        if(type & RESOURCE_TYPE_RENDER_TARGET)    add("RTV");
        return s.empty() ? "Raw" : s;
    }

    static uint64_t GetBufferDeviceAddress(VkBuffer buffer, VkDevice device)
    {
        VkBufferDeviceAddressInfoKHR bufferDeviceAddressInfo = {};
        bufferDeviceAddressInfo.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
        bufferDeviceAddressInfo.buffer = buffer;
        bufferDeviceAddressInfo.pNext = nullptr;
        return vkGetBufferDeviceAddress(device, &bufferDeviceAddressInfo);
    } 

    static VkPipelineLayout CreatePipelineLayout(VkDevice device, const std::vector<VkDescriptorSetLayout>& descriptorSetLayouts, const std::vector<VkPushConstantRange>& pushConstantRanges)
    {
        VkPipelineLayout layout;

        // 管道布局信息
        VkPipelineLayoutCreateInfo pipelineLayoutInfo = {};
        pipelineLayoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        pipelineLayoutInfo.setLayoutCount = (uint32_t)descriptorSetLayouts.size();
        pipelineLayoutInfo.pSetLayouts = descriptorSetLayouts.data();
        pipelineLayoutInfo.pushConstantRangeCount = (uint32_t)pushConstantRanges.size();
        pipelineLayoutInfo.pPushConstantRanges = pushConstantRanges.data();

        if (vkCreatePipelineLayout(device, &pipelineLayoutInfo, nullptr, &layout) != VK_SUCCESS)
        {
            LOG_FATAL("Failed to create pipeline layout!");
        }
        return layout;
    }

    static VkPushConstantRange GetPushConstantInfo(const PushConstantInfo& pushConstant)
    {
        VkPushConstantRange pushConstantRange{};
        pushConstantRange.stageFlags = ShaderFrequencyToVkStageFlags(pushConstant.frequency);
        pushConstantRange.offset = 0;
        pushConstantRange.size = pushConstant.size;

        return pushConstantRange;
    }

    static VkAccelerationStructureInstanceKHR AccelerationStructureInstanceInfoToVk(const RHIAccelerationStructureInstanceInfo& info)
    {
        VkAccelerationStructureInstanceKHR instance = {};
        instance.transform= {
            info.transform[0][0], info.transform[0][1], info.transform[0][2], info.transform[0][3],
            info.transform[1][0], info.transform[1][1], info.transform[1][2], info.transform[1][3],
            info.transform[2][0], info.transform[2][1], info.transform[2][2], info.transform[2][3],
        };
        instance.instanceCustomIndex = info.instanceIndex;
        instance.mask = info.mask;
        instance.instanceShaderBindingTableRecordOffset = info.shaderBindingTableOffset;
        instance.flags = RHIGeometryInstanceFlagsToVk(info.flags);
        // 引用分流（经典=blas句柄官方地址；nanite=cblas资源GetAddress()=占位官方地址，
        //   真址由GPU patch CS在TLAS build前覆写[IMPLICIT本质，CPU零真址知识]——占位/patch不对称
        //   是IMPLICIT固有不随资源化消失）
        instance.accelerationStructureReference = info.cblas ? info.cblas->GetAddress()
                                                             : ResourceCast(info.blas)->GetAddress();

        return instance;
    }

    static VkGeometryFlagsKHR RHIGeometryFlagsToVk(uint32_t flags)
    {
        VkGeometryFlagsKHR vkFlags = 0;
        if(flags & RHI_GEOMETRY_OPAQUE)                     vkFlags |= VK_GEOMETRY_OPAQUE_BIT_KHR;
        if(flags & RHI_GEOMETRY_NO_DUPLICATE_ANY_HIT)       vkFlags |= VK_GEOMETRY_NO_DUPLICATE_ANY_HIT_INVOCATION_BIT_KHR;
        return vkFlags;
    }

    // BLAS三角形geometry收录：三表同步收录
    // （几何/build range/尺寸查询maxPrimitiveCounts）。共享单VB/IB对上每切片一个IB窗口geometry
    // （UE segment形态），VB/stride/maxVertex全切片共享；空geometrySlices=LOG_FATAL（调用方守卫）
    static void PushBlasTriangleGeometry(
        std::vector<VkAccelerationStructureGeometryKHR>& outGeometries,
        std::vector<VkAccelerationStructureBuildRangeInfoKHR>& outBuildRanges,
        std::vector<uint32_t>& outMaxPrimitiveCounts,
        const RHIBottomLevelAccelerationStructureInfo& info,
        const VkDeviceOrHostAddressConstKHR& vertexBufferAddress,
        const VkDeviceOrHostAddressConstKHR& indexBufferAddress,
        uint32_t triangleNum,
        uint32_t indexOffset)
    {
        VkAccelerationStructureGeometryKHR geometry{};
        geometry.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
        geometry.flags = RHIGeometryFlagsToVk(info.geometryFlags);    // 默认OPAQUE
        geometry.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
        geometry.geometry.triangles.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
        geometry.geometry.triangles.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
        geometry.geometry.triangles.vertexData = vertexBufferAddress;
        geometry.geometry.triangles.maxVertex = info.vertexOffset / info.vertexStride + (info.vertexCount > 0 ? info.vertexCount - 1 : 0);
        geometry.geometry.triangles.vertexStride = info.vertexStride;
        geometry.geometry.triangles.indexType = VK_INDEX_TYPE_UINT32;
        geometry.geometry.triangles.indexData = indexBufferAddress;

        VkAccelerationStructureBuildRangeInfoKHR buildRange{};
        buildRange.primitiveCount = triangleNum;                          // 图元数目（三角形数目）
        buildRange.primitiveOffset = indexOffset;                         // index的起始偏移量（字节）
        buildRange.firstVertex = info.vertexOffset / info.vertexStride;   // 所有index将加上该值来索引vertex信息
        buildRange.transformOffset = 0;

        outGeometries.push_back(geometry);
        outBuildRanges.push_back(buildRange);
        outMaxPrimitiveCounts.push_back(triangleNum);
    }

    // CLAS TriangleCluster op 的 InputInfo 装配：
    // asCount=maxAccelerationStructureCount（尺寸查询传1=per-AS语义、批量构建传N）；triangleClusters为host侧
    // 批量约束，生命周期须覆盖录制消费期（调用方栈上持有即可）。EXPLICIT=我们拍板的孤立形态（生产恒走IMPLICIT旁路）
    static VkClusterAccelerationStructureInputInfoNV MakeClusterTriangleClusterInputInfo(
        VkClusterAccelerationStructureTriangleClusterInputNV& triangleClusters,
        uint32_t asCount)
    {
        VkClusterAccelerationStructureInputInfoNV input = {};
        input.sType = VK_STRUCTURE_TYPE_CLUSTER_ACCELERATION_STRUCTURE_INPUT_INFO_NV;
        input.maxAccelerationStructureCount = asCount;
        input.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
        input.opType = VK_CLUSTER_ACCELERATION_STRUCTURE_OP_TYPE_BUILD_TRIANGLE_CLUSTER_NV;
        input.opMode = VK_CLUSTER_ACCELERATION_STRUCTURE_OP_MODE_EXPLICIT_DESTINATIONS_NV;
        input.opInput.pTriangleClusters = &triangleClusters;
        return input;
    }

    static VkBuildAccelerationStructureFlagsKHR RHIBuildFlagsToVk(uint32_t flags)
    {
        VkBuildAccelerationStructureFlagsKHR vkFlags = 0;
        if(flags & RHI_BUILD_ALLOW_UPDATE)                  vkFlags |= VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR;
        if(flags & RHI_BUILD_PREFER_FAST_TRACE)             vkFlags |= VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
        if(flags & RHI_BUILD_PREFER_FAST_BUILD)             vkFlags |= VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR;
        return vkFlags;
    }

    static VkGeometryInstanceFlagsKHR RHIGeometryInstanceFlagsToVk(uint32_t flags)
    {
        VkGeometryInstanceFlagsKHR vkFlags = 0;
        if(flags & RHI_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE)       vkFlags |= VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
        if(flags & RHI_GEOMETRY_INSTANCE_TRIANGLE_FRONT_COUNTERCLOCKWISE)    vkFlags |= VK_GEOMETRY_INSTANCE_TRIANGLE_FRONT_COUNTERCLOCKWISE_BIT_KHR;
        if(flags & RHI_GEOMETRY_INSTANCE_FORCE_OPAQUE)                       vkFlags |= VK_GEOMETRY_INSTANCE_FORCE_OPAQUE_BIT_KHR;
        if(flags & RHI_GEOMETRY_INSTANCE_FORCE_NO_OPAQUE)                    vkFlags |= VK_GEOMETRY_INSTANCE_FORCE_NO_OPAQUE_BIT_KHR;
        return vkFlags;
    }

    static VkFormat RHIFormatToVkFormat(const RHIFormat& pixelFormat)
    {
        VkFormat format;

        switch (pixelFormat) {
        case FORMAT_UKNOWN:                format = VK_FORMAT_UNDEFINED;               break;

        case FORMAT_R8_SRGB:               format = VK_FORMAT_R8_SRGB;                 break;
        case FORMAT_R8G8_SRGB:             format = VK_FORMAT_R8G8_SRGB;               break;
        case FORMAT_R8G8B8_SRGB:           format = VK_FORMAT_R8G8B8_SRGB;             break;
        case FORMAT_R8G8B8A8_SRGB:         format = VK_FORMAT_R8G8B8A8_SRGB;           break;
        case FORMAT_B8G8R8A8_SRGB:         format = VK_FORMAT_B8G8R8A8_SRGB;           break;

        case FORMAT_R16_SFLOAT:            format = VK_FORMAT_R16_SFLOAT;              break;
        case FORMAT_R16G16_SFLOAT:         format = VK_FORMAT_R16G16_SFLOAT;           break;
        case FORMAT_R16G16B16_SFLOAT:      format = VK_FORMAT_R16G16B16_SFLOAT;        break;
        case FORMAT_R16G16B16A16_SFLOAT:   format = VK_FORMAT_R16G16B16A16_SFLOAT;     break;
        case FORMAT_R32_SFLOAT:            format = VK_FORMAT_R32_SFLOAT;              break;
        case FORMAT_R32G32_SFLOAT:         format = VK_FORMAT_R32G32_SFLOAT;           break;
        case FORMAT_R32G32B32_SFLOAT:      format = VK_FORMAT_R32G32B32_SFLOAT;        break;
        case FORMAT_R32G32B32A32_SFLOAT:   format = VK_FORMAT_R32G32B32A32_SFLOAT;     break;

        case FORMAT_R8_UNORM:             format = VK_FORMAT_R8_UNORM;                break;
        case FORMAT_R8G8_UNORM:           format = VK_FORMAT_R8G8_UNORM;              break;
        case FORMAT_R8G8B8_UNORM:         format = VK_FORMAT_R8G8B8_UNORM;            break;
        case FORMAT_R8G8B8A8_UNORM:       format = VK_FORMAT_R8G8B8A8_UNORM;          break;
        case FORMAT_R16_UNORM:            format = VK_FORMAT_R16_UNORM;               break;
        case FORMAT_R16G16_UNORM:         format = VK_FORMAT_R16G16_UNORM;            break;
        case FORMAT_R16G16B16_UNORM:      format = VK_FORMAT_R16G16B16_UNORM;         break;
        case FORMAT_R16G16B16A16_UNORM:   format = VK_FORMAT_R16G16B16A16_UNORM;      break;

        case FORMAT_R8_SNORM:             format = VK_FORMAT_R8_SNORM;                break;
        case FORMAT_R8G8_SNORM:           format = VK_FORMAT_R8G8_SNORM;              break;
        case FORMAT_R8G8B8_SNORM:         format = VK_FORMAT_R8G8B8_SNORM;            break;
        case FORMAT_R8G8B8A8_SNORM:       format = VK_FORMAT_R8G8B8A8_SNORM;          break;
        case FORMAT_R16_SNORM:            format = VK_FORMAT_R16_SNORM;               break;
        case FORMAT_R16G16_SNORM:         format = VK_FORMAT_R16G16_SNORM;            break;
        case FORMAT_R16G16B16_SNORM:      format = VK_FORMAT_R16G16B16_SNORM;         break;
        case FORMAT_R16G16B16A16_SNORM:   format = VK_FORMAT_R16G16B16A16_SNORM;      break;

        case FORMAT_R8_UINT:              format = VK_FORMAT_R8_UINT;                 break;
        case FORMAT_R8G8_UINT:            format = VK_FORMAT_R8G8_UINT;               break;
        case FORMAT_R8G8B8_UINT:          format = VK_FORMAT_R8G8B8_UINT;             break;
        case FORMAT_R8G8B8A8_UINT:        format = VK_FORMAT_R8G8B8A8_UINT;           break;
        case FORMAT_R16_UINT:             format = VK_FORMAT_R16_UINT;                break;
        case FORMAT_R16G16_UINT:          format = VK_FORMAT_R16G16_UINT;             break;
        case FORMAT_R16G16B16_UINT:       format = VK_FORMAT_R16G16B16_UINT;          break;
        case FORMAT_R16G16B16A16_UINT:    format = VK_FORMAT_R16G16B16A16_UINT;       break;
        case FORMAT_R32_UINT:             format = VK_FORMAT_R32_UINT;                break;
        case FORMAT_R32G32_UINT:          format = VK_FORMAT_R32G32_UINT;             break;
        case FORMAT_R32G32B32_UINT:       format = VK_FORMAT_R32G32B32_UINT;          break;
        case FORMAT_R32G32B32A32_UINT:    format = VK_FORMAT_R32G32B32A32_UINT;       break;

        case FORMAT_R8_SINT:              format = VK_FORMAT_R8_SINT;                 break;
        case FORMAT_R8G8_SINT:            format = VK_FORMAT_R8G8_SINT;               break;
        case FORMAT_R8G8B8_SINT:          format = VK_FORMAT_R8G8B8_SINT;             break;
        case FORMAT_R8G8B8A8_SINT:        format = VK_FORMAT_R8G8B8A8_SINT;           break;
        case FORMAT_R16_SINT:             format = VK_FORMAT_R16_SINT;                break;
        case FORMAT_R16G16_SINT:          format = VK_FORMAT_R16G16_SINT;             break;
        case FORMAT_R16G16B16_SINT:       format = VK_FORMAT_R16G16B16_SINT;          break;
        case FORMAT_R16G16B16A16_SINT:    format = VK_FORMAT_R16G16B16A16_SINT;       break;
        case FORMAT_R32_SINT:             format = VK_FORMAT_R32_SINT;                break;
        case FORMAT_R32G32_SINT:          format = VK_FORMAT_R32G32_SINT;             break;
        case FORMAT_R32G32B32_SINT:       format = VK_FORMAT_R32G32B32_SINT;          break;
        case FORMAT_R32G32B32A32_SINT:    format = VK_FORMAT_R32G32B32A32_SINT;       break;

        case FORMAT_D32_SFLOAT:           format = VK_FORMAT_D32_SFLOAT;              break;
        case FORMAT_D32_SFLOAT_S8_UINT:   format = VK_FORMAT_D32_SFLOAT_S8_UINT;      break;
        case FORMAT_D24_UNORM_S8_UINT:    format = VK_FORMAT_D24_UNORM_S8_UINT;       break;

        case FORMAT_A2R10G10B10_SNORM:    format = VK_FORMAT_A2R10G10B10_SNORM_PACK32;  break;
        case FORMAT_A2R10G10B10_UNORM:    format = VK_FORMAT_A2R10G10B10_UNORM_PACK32;  break;
        case FORMAT_A2R10G10B10_SINT:     format = VK_FORMAT_A2R10G10B10_SINT_PACK32;   break;
        case FORMAT_A2R10G10B10_UINT:     format = VK_FORMAT_A2R10G10B10_UINT_PACK32;   break;
        case FORMAT_B10G11R11_UFLOAT:     format = VK_FORMAT_B10G11R11_UFLOAT_PACK32;   break;
        case FORMAT_E5B9G9R9_UFLOAT:      format = VK_FORMAT_E5B9G9R9_UFLOAT_PACK32;    break;

        default:                          format = VK_FORMAT_UNDEFINED;               break;
        }

        return format;
    }

    static RHIFormat VkFormatToRHIFormat(const VkFormat& vkFormat)
    {
        RHIFormat format;

        switch (vkFormat) {
        case VK_FORMAT_UNDEFINED:            format = FORMAT_UKNOWN;                  break;

        case VK_FORMAT_R8_SRGB:              format = FORMAT_R8_SRGB;                 break;
        case VK_FORMAT_R8G8_SRGB:            format = FORMAT_R8G8_SRGB;               break;
        case VK_FORMAT_R8G8B8_SRGB:          format = FORMAT_R8G8B8_SRGB;             break;
        case VK_FORMAT_R8G8B8A8_SRGB:        format = FORMAT_R8G8B8A8_SRGB;           break;
        case VK_FORMAT_B8G8R8A8_SRGB:        format = FORMAT_B8G8R8A8_SRGB;           break;

        case VK_FORMAT_R16_SFLOAT:           format = FORMAT_R16_SFLOAT;              break;
        case VK_FORMAT_R16G16_SFLOAT:        format = FORMAT_R16G16_SFLOAT;           break;
        case VK_FORMAT_R16G16B16_SFLOAT:     format = FORMAT_R16G16B16_SFLOAT;        break;
        case VK_FORMAT_R16G16B16A16_SFLOAT:  format = FORMAT_R16G16B16A16_SFLOAT;     break;
        case VK_FORMAT_R32_SFLOAT:           format = FORMAT_R32_SFLOAT;              break;
        case VK_FORMAT_R32G32_SFLOAT:        format = FORMAT_R32G32_SFLOAT;           break;
        case VK_FORMAT_R32G32B32_SFLOAT:     format = FORMAT_R32G32B32_SFLOAT;        break;
        case VK_FORMAT_R32G32B32A32_SFLOAT:  format = FORMAT_R32G32B32A32_SFLOAT;     break;

        case VK_FORMAT_R8_UNORM:             format = FORMAT_R8_UNORM;                break;
        case VK_FORMAT_R8G8_UNORM:           format = FORMAT_R8G8_UNORM;              break;
        case VK_FORMAT_R8G8B8_UNORM:         format = FORMAT_R8G8B8_UNORM;            break;
        case VK_FORMAT_R8G8B8A8_UNORM:       format = FORMAT_R8G8B8A8_UNORM;          break;
        case VK_FORMAT_R16_UNORM:            format = FORMAT_R16_UNORM;               break;
        case VK_FORMAT_R16G16_UNORM:         format = FORMAT_R16G16_UNORM;            break;
        case VK_FORMAT_R16G16B16_UNORM:      format = FORMAT_R16G16B16_UNORM;         break;
        case VK_FORMAT_R16G16B16A16_UNORM:   format = FORMAT_R16G16B16A16_UNORM;      break;

        case VK_FORMAT_R8_SNORM:             format = FORMAT_R8_SNORM;                break;
        case VK_FORMAT_R8G8_SNORM:           format = FORMAT_R8G8_SNORM;              break;
        case VK_FORMAT_R8G8B8_SNORM:         format = FORMAT_R8G8B8_SNORM;            break;
        case VK_FORMAT_R8G8B8A8_SNORM:       format = FORMAT_R8G8B8A8_SNORM;          break;
        case VK_FORMAT_R16_SNORM:            format = FORMAT_R16_SNORM;               break;
        case VK_FORMAT_R16G16_SNORM:         format = FORMAT_R16G16_SNORM;            break;
        case VK_FORMAT_R16G16B16_SNORM:      format = FORMAT_R16G16B16_SNORM;         break;
        case VK_FORMAT_R16G16B16A16_SNORM:   format = FORMAT_R16G16B16A16_SNORM;      break;

        case VK_FORMAT_R8_UINT:              format = FORMAT_R8_UINT;                 break;
        case VK_FORMAT_R8G8_UINT:            format = FORMAT_R8G8_UINT;               break;
        case VK_FORMAT_R8G8B8_UINT:          format = FORMAT_R8G8B8_UINT;             break;
        case VK_FORMAT_R8G8B8A8_UINT:        format = FORMAT_R8G8B8A8_UINT;           break;
        case VK_FORMAT_R16_UINT:             format = FORMAT_R16_UINT;                break;
        case VK_FORMAT_R16G16_UINT:          format = FORMAT_R16G16_UINT;             break;
        case VK_FORMAT_R16G16B16_UINT:       format = FORMAT_R16G16B16_UINT;          break;
        case VK_FORMAT_R16G16B16A16_UINT:    format = FORMAT_R16G16B16A16_UINT;       break;
        case VK_FORMAT_R32_UINT:             format = FORMAT_R32_UINT;                break;
        case VK_FORMAT_R32G32_UINT:          format = FORMAT_R32G32_UINT;             break;
        case VK_FORMAT_R32G32B32_UINT:       format = FORMAT_R32G32B32_UINT;          break;
        case VK_FORMAT_R32G32B32A32_UINT:    format = FORMAT_R32G32B32A32_UINT;       break;

        case VK_FORMAT_R8_SINT:              format = FORMAT_R8_SINT;                 break;
        case VK_FORMAT_R8G8_SINT:            format = FORMAT_R8G8_SINT;               break;
        case VK_FORMAT_R8G8B8_SINT:          format = FORMAT_R8G8B8_SINT;             break;
        case VK_FORMAT_R8G8B8A8_SINT:        format = FORMAT_R8G8B8A8_SINT;           break;
        case VK_FORMAT_R16_SINT:             format = FORMAT_R16_SINT;                break;
        case VK_FORMAT_R16G16_SINT:          format = FORMAT_R16G16_SINT;             break;
        case VK_FORMAT_R16G16B16_SINT:       format = FORMAT_R16G16B16_SINT;          break;
        case VK_FORMAT_R16G16B16A16_SINT:    format = FORMAT_R16G16B16A16_SINT;       break;
        case VK_FORMAT_R32_SINT:             format = FORMAT_R32_SINT;                break;
        case VK_FORMAT_R32G32_SINT:          format = FORMAT_R32G32_SINT;             break;
        case VK_FORMAT_R32G32B32_SINT:       format = FORMAT_R32G32B32_SINT;          break;
        case VK_FORMAT_R32G32B32A32_SINT:    format = FORMAT_R32G32B32A32_SINT;       break;

        case VK_FORMAT_D32_SFLOAT:           format = FORMAT_D32_SFLOAT;              break;
        case VK_FORMAT_D32_SFLOAT_S8_UINT:   format = FORMAT_D32_SFLOAT_S8_UINT;      break;
        case VK_FORMAT_D24_UNORM_S8_UINT:    format = FORMAT_D24_UNORM_S8_UINT;       break;
        
        case VK_FORMAT_A2R10G10B10_SNORM_PACK32:    format = FORMAT_A2R10G10B10_SNORM;  break;
        case VK_FORMAT_A2R10G10B10_UNORM_PACK32:    format = FORMAT_A2R10G10B10_UNORM;  break;
        case VK_FORMAT_A2R10G10B10_SINT_PACK32:     format = FORMAT_A2R10G10B10_SINT;   break;
        case VK_FORMAT_A2R10G10B10_UINT_PACK32:     format = FORMAT_A2R10G10B10_UINT;   break;
        case VK_FORMAT_B10G11R11_UFLOAT_PACK32:     format = FORMAT_B10G11R11_UFLOAT;   break;
        case VK_FORMAT_E5B9G9R9_UFLOAT_PACK32:      format = FORMAT_E5B9G9R9_UFLOAT;    break;

        default:                             format = FORMAT_UKNOWN;                   break;
        }

        return format;
    }

    static RHIFormat SpvFormatToRHIFormat(const SpvReflectFormat& spvFormat)
    {
        RHIFormat format;

        switch (spvFormat) {
        case SPV_REFLECT_FORMAT_UNDEFINED:              format = FORMAT_UKNOWN;                 break;
        case SPV_REFLECT_FORMAT_R16_UINT:               format = FORMAT_R16_UINT;               break;
        case SPV_REFLECT_FORMAT_R16_SINT:               format = FORMAT_R16_SINT;               break;
        case SPV_REFLECT_FORMAT_R16_SFLOAT:             format = FORMAT_R16_SFLOAT;             break;
        case SPV_REFLECT_FORMAT_R16G16_UINT:            format = FORMAT_R16G16_UINT;            break;
        case SPV_REFLECT_FORMAT_R16G16_SINT:            format = FORMAT_R16G16_SINT;            break;
        case SPV_REFLECT_FORMAT_R16G16_SFLOAT:          format = FORMAT_R16G16_SFLOAT;          break;
        case SPV_REFLECT_FORMAT_R16G16B16_UINT:         format = FORMAT_R16G16B16_UINT;         break;
        case SPV_REFLECT_FORMAT_R16G16B16_SINT:         format = FORMAT_R16G16B16_SINT;         break;
        case SPV_REFLECT_FORMAT_R16G16B16_SFLOAT:       format = FORMAT_R16G16B16_SFLOAT;       break;
        case SPV_REFLECT_FORMAT_R16G16B16A16_UINT:      format = FORMAT_R16G16B16A16_UINT;      break;
        case SPV_REFLECT_FORMAT_R16G16B16A16_SINT:      format = FORMAT_R16G16B16A16_SINT;      break;
        case SPV_REFLECT_FORMAT_R16G16B16A16_SFLOAT:    format = FORMAT_R16G16B16A16_SFLOAT;    break;
        case SPV_REFLECT_FORMAT_R32_UINT:               format = FORMAT_R32_UINT;               break;
        case SPV_REFLECT_FORMAT_R32_SINT:               format = FORMAT_R32_SINT;               break;
        case SPV_REFLECT_FORMAT_R32_SFLOAT:             format = FORMAT_R32_SFLOAT;             break;
        case SPV_REFLECT_FORMAT_R32G32_UINT:            format = FORMAT_R32G32_UINT;            break;
        case SPV_REFLECT_FORMAT_R32G32_SINT:            format = FORMAT_R32G32_SINT;            break;
        case SPV_REFLECT_FORMAT_R32G32_SFLOAT:          format = FORMAT_R32G32_SFLOAT;          break;
        case SPV_REFLECT_FORMAT_R32G32B32_UINT:         format = FORMAT_R32G32B32_UINT;         break;
        case SPV_REFLECT_FORMAT_R32G32B32_SINT:         format = FORMAT_R32G32B32_SINT;         break;
        case SPV_REFLECT_FORMAT_R32G32B32_SFLOAT:       format = FORMAT_R32G32B32_SFLOAT;       break;
        case SPV_REFLECT_FORMAT_R32G32B32A32_UINT:      format = FORMAT_R32G32B32A32_UINT;      break;
        case SPV_REFLECT_FORMAT_R32G32B32A32_SINT:      format = FORMAT_R32G32B32A32_SINT;      break;
        case SPV_REFLECT_FORMAT_R32G32B32A32_SFLOAT:    format = FORMAT_R32G32B32A32_SFLOAT;    break;  
        default:                                        LOG_FATAL("Unsupported reflect format type!"); 
        }

        return format;
    }

    static VmaMemoryUsage MemoryUsageToVma(MemoryUsage memoryUsage)
    {
        VmaMemoryUsage usage;
        switch (memoryUsage) {
        case MEMORY_USAGE_UNKNOWN:      usage = VMA_MEMORY_USAGE_UNKNOWN;       break;
        case MEMORY_USAGE_GPU_ONLY:     usage = VMA_MEMORY_USAGE_GPU_ONLY;      break;
        case MEMORY_USAGE_CPU_ONLY:     usage = VMA_MEMORY_USAGE_CPU_ONLY;      break;
        case MEMORY_USAGE_CPU_TO_GPU:   usage = VMA_MEMORY_USAGE_CPU_TO_GPU;    break;
        case MEMORY_USAGE_GPU_TO_CPU:   usage = VMA_MEMORY_USAGE_GPU_TO_CPU;    break;
        default:                        usage = VMA_MEMORY_USAGE_UNKNOWN;       break;
        }

        return usage;
    }

    static VkBufferUsageFlags ResourceTypeToBufferUsage(ResourceType type)
    {
        VkBufferUsageFlags usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
        if (type & RESOURCE_TYPE_UNIFORM_BUFFER)        usage |= VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
        if (type & RESOURCE_TYPE_RW_BUFFER)             usage |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        if (type & RESOURCE_TYPE_BUFFER)                usage |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        if (type & RESOURCE_TYPE_INDEX_BUFFER)          usage |= VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
        if (type & RESOURCE_TYPE_VERTEX_BUFFER)         usage |= VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
        if (type & RESOURCE_TYPE_INDIRECT_BUFFER)       usage |= VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
        if (type & RESOURCE_TYPE_RAY_TRACING)           usage |= VK_BUFFER_USAGE_SHADER_BINDING_TABLE_BIT_KHR | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;

        return usage;
    }

    static VkSharingMode ResourceSharingModeToSharingMode(ResourceSharingMode sharingMode)
    {
        VkSharingMode mode;
        switch (sharingMode)
        {
        case RESOURCE_SHARING_TYPE_EXCLUSIVE:       mode = VK_SHARING_MODE_EXCLUSIVE;   break;
        case RESOURCE_SHARING_TYPE_CONCURRENT:      mode = VK_SHARING_MODE_CONCURRENT;  break;
        default:                                    mode = VK_SHARING_MODE_EXCLUSIVE;   break;
        }
        return mode;
    }

    static VkBufferUsageFlags ResourceTypeToImageUsage(ResourceType type)
    {
        VkImageUsageFlags usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        if (type & RESOURCE_TYPE_TEXTURE)               usage |= VK_IMAGE_USAGE_SAMPLED_BIT;
        if (type & RESOURCE_TYPE_RW_TEXTURE)            usage |= VK_IMAGE_USAGE_STORAGE_BIT;

        return usage;
    }

    static VkFilter FilterTypeToVk(FilterType filterType)
    {
        VkFilter filter;
        switch (filterType) {
        case FILTER_TYPE_NEAREST:   filter = VK_FILTER_NEAREST;     break;
        case FILTER_TYPE_LINEAR:    filter = VK_FILTER_LINEAR;      break;
        default:                    filter = VK_FILTER_LINEAR;      break;
        }

        return  filter;
    }

    static VkSamplerAddressMode AddressModeToVk(AddressMode addressMode)
    {
        VkSamplerAddressMode mode;
        switch (addressMode) {
        case ADDRESS_MODE_MIRROR:               mode = VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;     break;
        case ADDRESS_MODE_REPEAT:               mode = VK_SAMPLER_ADDRESS_MODE_REPEAT;              break;   
        case ADDRESS_MODE_CLAMP_TO_EDGE:        mode = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;       break;
        case ADDRESS_MODE_CLAMP_TO_BORDER:      mode = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;     break;
        default:                                mode = VK_SAMPLER_ADDRESS_MODE_REPEAT;              break;
        }

        return mode;
    }

    static VkSamplerMipmapMode MipMapModeToVk(MipMapMode mipMapMode)
    {
        VkSamplerMipmapMode mode;
        switch (mipMapMode) {
        case MIPMAP_MODE_NEAREST:   mode = VK_SAMPLER_MIPMAP_MODE_NEAREST;  break;
        case MIPMAP_MODE_LINEAR:    mode = VK_SAMPLER_MIPMAP_MODE_LINEAR;   break;
        default:                    mode = VK_SAMPLER_MIPMAP_MODE_NEAREST;  break;
        }

        return mode;
    }
    
    static VkCompareOp CompareFunctionToVk(CompareFunction compareFunction)
    {
        VkCompareOp compare;
        switch (compareFunction) {
        case COMPARE_FUNCTION_LESS:             compare = VK_COMPARE_OP_LESS;               break;
        case COMPARE_FUNCTION_LESS_EQUAL:       compare = VK_COMPARE_OP_LESS_OR_EQUAL;      break;
        case COMPARE_FUNCTION_GREATER:          compare = VK_COMPARE_OP_GREATER;            break;
        case COMPARE_FUNCTION_GREATER_EQUAL:    compare = VK_COMPARE_OP_GREATER_OR_EQUAL;   break;
        case COMPARE_FUNCTION_EQUAL:            compare = VK_COMPARE_OP_EQUAL;              break;
        case COMPARE_FUNCTION_NOT_EQUAL:        compare = VK_COMPARE_OP_NOT_EQUAL;          break;
        case COMPARE_FUNCTION_NEVER:            compare = VK_COMPARE_OP_NEVER;              break;
        case COMPARE_FUNCTION_ALWAYS:           compare = VK_COMPARE_OP_ALWAYS;             break;
        default:                                compare = VK_COMPARE_OP_NEVER;              break;
        }

        return compare;
    }

    static VkSamplerReductionMode SamplerReductionModeToVk(SamplerReductionMode reductionMode)
    {
        VkSamplerReductionMode mode = VK_SAMPLER_REDUCTION_MODE_WEIGHTED_AVERAGE;
        switch (reductionMode) {
        case SAMPLER_REDUCTION_MODE_WEIGHTED_AVERAGE:   mode = VK_SAMPLER_REDUCTION_MODE_WEIGHTED_AVERAGE; break;
        case SAMPLER_REDUCTION_MODE_MIN:                mode = VK_SAMPLER_REDUCTION_MODE_MIN; break;
        case SAMPLER_REDUCTION_MODE_MAX:                mode = VK_SAMPLER_REDUCTION_MODE_MAX; break;
        default:                                        mode = VK_SAMPLER_REDUCTION_MODE_WEIGHTED_AVERAGE; break;
        }

        return mode;
    }

    static VkImageViewType TextureViewTypeToVk(TextureViewType textureViewType)
    {
        VkImageViewType type;
        switch (textureViewType) {
        case VIEW_TYPE_1D:              type = VK_IMAGE_VIEW_TYPE_1D;           break;
        case VIEW_TYPE_2D:              type = VK_IMAGE_VIEW_TYPE_2D;           break;
        case VIEW_TYPE_3D:              type = VK_IMAGE_VIEW_TYPE_3D;           break;
        case VIEW_TYPE_CUBE:            type = VK_IMAGE_VIEW_TYPE_CUBE;         break;
        case VIEW_TYPE_1D_ARRAY:        type = VK_IMAGE_VIEW_TYPE_1D_ARRAY;     break;
        case VIEW_TYPE_2D_ARRAY:        type = VK_IMAGE_VIEW_TYPE_2D_ARRAY;     break;
        case VIEW_TYPE_CUBE_ARRAY:      type = VK_IMAGE_VIEW_TYPE_CUBE_ARRAY;   break;
        default:                        type = VK_IMAGE_VIEW_TYPE_2D;           break;
        }
        
        return type;
    }

    static ShaderFrequency SpvShaderStageToFrequency(SpvReflectShaderStageFlagBits spvShaderStage)
    {
        ShaderFrequency frequency;
        switch (spvShaderStage) {
        case SPV_REFLECT_SHADER_STAGE_VERTEX_BIT:               frequency = SHADER_FREQUENCY_VERTEX;         break;
        case SPV_REFLECT_SHADER_STAGE_GEOMETRY_BIT:             frequency = SHADER_FREQUENCY_GEOMETRY;       break;
        case SPV_REFLECT_SHADER_STAGE_FRAGMENT_BIT:             frequency = SHADER_FREQUENCY_FRAGMENT;       break;
        case SPV_REFLECT_SHADER_STAGE_COMPUTE_BIT:              frequency = SHADER_FREQUENCY_COMPUTE;        break;
        case SPV_REFLECT_SHADER_STAGE_MESH_BIT_NV:              frequency = SHADER_FREQUENCY_MESH;           break;
        case SPV_REFLECT_SHADER_STAGE_RAYGEN_BIT_KHR:           frequency = SHADER_FREQUENCY_RAY_GEN;        break;
        case SPV_REFLECT_SHADER_STAGE_ANY_HIT_BIT_KHR:          frequency = SHADER_FREQUENCY_ANY_HIT;        break;
        case SPV_REFLECT_SHADER_STAGE_CLOSEST_HIT_BIT_KHR:      frequency = SHADER_FREQUENCY_CLOSEST_HIT;    break;
        case SPV_REFLECT_SHADER_STAGE_MISS_BIT_KHR:             frequency = SHADER_FREQUENCY_RAY_MISS;       break;
        case SPV_REFLECT_SHADER_STAGE_INTERSECTION_BIT_KHR:     frequency = SHADER_FREQUENCY_INTERSECTION;   break;
        default:                                                frequency = SHADER_FREQUENCY_ALL;            break;
        }

        return frequency;
    }

    static ResourceType SpvDescriptorTypeToResourceType (SpvReflectDescriptorType descriptorType)
    {
        ResourceType resourceType;
        switch (descriptorType) {
        case SPV_REFLECT_DESCRIPTOR_TYPE_SAMPLER:                       resourceType = RESOURCE_TYPE_SAMPLER;                   break;
        case SPV_REFLECT_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:        resourceType = RESOURCE_TYPE_COMBINED_IMAGE_SAMPLER;    break;
        case SPV_REFLECT_DESCRIPTOR_TYPE_SAMPLED_IMAGE:                 resourceType = RESOURCE_TYPE_TEXTURE;                   break;
        case SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_IMAGE:                 resourceType = RESOURCE_TYPE_RW_TEXTURE;                break;
        case SPV_REFLECT_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER:          resourceType = RESOURCE_TYPE_TEXEL_BUFFER;              break;
        case SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER:          resourceType = RESOURCE_TYPE_RW_TEXEL_BUFFER;           break;
        case SPV_REFLECT_DESCRIPTOR_TYPE_UNIFORM_BUFFER:                resourceType = RESOURCE_TYPE_UNIFORM_BUFFER;            break;
        case SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_BUFFER:                resourceType = RESOURCE_TYPE_RW_BUFFER;                 break;
        case SPV_REFLECT_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC:        resourceType = RESOURCE_TYPE_UNIFORM_BUFFER;            break;
        case SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC:        resourceType = RESOURCE_TYPE_RW_BUFFER;                 break;
        case SPV_REFLECT_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR:    resourceType = RESOURCE_TYPE_RAY_TRACING;               break;
        default:                                                        LOG_FATAL("Unsupported reflect descriptor type!"); 
        }

        return resourceType;
    }

    static TextureViewType SpvDimToTextureViewType(SpvDim dim, bool isArray)
    {
        TextureViewType viewType;
        switch (dim) {
        case SpvDim1D:      viewType = isArray ? VIEW_TYPE_1D_ARRAY : VIEW_TYPE_1D;         break;
        case SpvDim2D:      viewType = isArray ? VIEW_TYPE_2D_ARRAY : VIEW_TYPE_2D;         break;
        case SpvDim3D:      viewType = isArray ? VIEW_TYPE_UNDEFINED : VIEW_TYPE_3D;        break;
        case SpvDimCube:    viewType = isArray ? VIEW_TYPE_CUBE_ARRAY : VIEW_TYPE_CUBE;     break;
        default:            LOG_FATAL("Unsupported texture view type!");  
        }
        
        return viewType;
    }

    static VkDescriptorType ResourceTypeToVk(ResourceType resourceType)
    {
        VkDescriptorType descriptorType;
        switch (resourceType) {
            case RESOURCE_TYPE_SAMPLER:                 descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;                        break;
            case RESOURCE_TYPE_TEXTURE_CUBE:            descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;                  break;
            case RESOURCE_TYPE_TEXTURE:                 descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;                  break;
            case RESOURCE_TYPE_RW_TEXTURE:              descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;                  break;
            case RESOURCE_TYPE_COMBINED_IMAGE_SAMPLER:  descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;         break;
            case RESOURCE_TYPE_BUFFER:                  descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;                 break;
            case RESOURCE_TYPE_RW_BUFFER:               descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;                 break;
            case RESOURCE_TYPE_UNIFORM_BUFFER:          descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;                 break;
            case RESOURCE_TYPE_TEXEL_BUFFER:            descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER;           break;
            case RESOURCE_TYPE_RW_TEXEL_BUFFER:         descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER;           break;
            case RESOURCE_TYPE_RAY_TRACING:             descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;     break;   
            default:                                    LOG_FATAL("Unsupported resource type!");  
        }
        return descriptorType;
    }

    static VkImageLayout ResourceTypeToImageLayout(ResourceType resourceType)
    {
        VkImageLayout imageLayout;
        switch (resourceType) {

            case RESOURCE_TYPE_TEXTURE:                 imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;         break;
            case RESOURCE_TYPE_TEXTURE_CUBE:            imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;         break;
            case RESOURCE_TYPE_RW_TEXTURE:              imageLayout = VK_IMAGE_LAYOUT_GENERAL;                          break;
            case RESOURCE_TYPE_COMBINED_IMAGE_SAMPLER:  imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;         break;
            default:                                    LOG_FATAL("Unsupported resource type!");
        }
        return imageLayout;
    }

    static VkImageLayout DescriptorToImageLayout(RHIResourceState state, ResourceType resourceType)
    {
        return state != RESOURCE_STATE_UNDEFINED ?
            ResourceStateToImageLayout(state) :
            ResourceTypeToImageLayout(resourceType);
    }

    static VkImageAspectFlags TextureAspectToVk(TextureAspectFlags flags) 
    {
        VkImageAspectFlags aspectFlags = 0;
        if(flags & TEXTURE_ASPECT_COLOR)                aspectFlags |= VK_IMAGE_ASPECT_COLOR_BIT;
        if(flags & TEXTURE_ASPECT_DEPTH)                aspectFlags |= VK_IMAGE_ASPECT_DEPTH_BIT;
        if(flags & TEXTURE_ASPECT_STENCIL)              aspectFlags |= VK_IMAGE_ASPECT_STENCIL_BIT;
        return aspectFlags;
    }
    
    static VkAccessFlags ResourceStateToAccessFlags(RHIResourceState state, VkQueueFlags queueFlags)
    {
        const bool graphics = (queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0;
        const bool compute  = graphics || (queueFlags & VK_QUEUE_COMPUTE_BIT) != 0;

        VkAccessFlags accessFlags = VK_ACCESS_NONE;
        switch (state) {
        case RESOURCE_STATE_UNDEFINED:                      accessFlags = VK_ACCESS_NONE;                                           break;     // 无效？
        case RESOURCE_STATE_COMMON:                         accessFlags = VK_ACCESS_NONE;                                           break;     // 无效？
        case RESOURCE_STATE_PRESENT:                        accessFlags = VK_ACCESS_NONE;                                           break;     // 无效？
        case RESOURCE_STATE_TRANSFER_SRC:                   accessFlags = VK_ACCESS_TRANSFER_READ_BIT;                              break;
        case RESOURCE_STATE_TRANSFER_DST:                   accessFlags = VK_ACCESS_TRANSFER_WRITE_BIT;                             break;
        case RESOURCE_STATE_VERTEX_BUFFER:                  accessFlags = graphics ? VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT : VK_ACCESS_NONE;                      break;
        case RESOURCE_STATE_INDEX_BUFFER:                   accessFlags = graphics ? VK_ACCESS_INDEX_READ_BIT : VK_ACCESS_NONE;                               break;
        case RESOURCE_STATE_COLOR_ATTACHMENT:               accessFlags = graphics ? (VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT) : VK_ACCESS_NONE;               break;     // 须含READ：loadOp=LOAD的附件读（sync validation实证缺位导致READ_AFTER_WRITE竞态）
        case RESOURCE_STATE_DEPTH_STENCIL_ATTACHMENT:       accessFlags = graphics ? (VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT) : VK_ACCESS_NONE;       break;     // 须含READ+EARLY/LATE_FRAGMENT_TESTS阶段（深度附件读在fragment test阶段）
        case RESOURCE_STATE_UNORDERED_ACCESS:               accessFlags = compute ? (VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT) : VK_ACCESS_NONE; break;
        case RESOURCE_STATE_SHADER_RESOURCE:                accessFlags = compute ? VK_ACCESS_SHADER_READ_BIT : VK_ACCESS_NONE;                               break;
        case RESOURCE_STATE_INDIRECT_ARGUMENT:              accessFlags = graphics ? (VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_COMMAND_PREPROCESS_READ_BIT_EXT | VK_ACCESS_COMMAND_PREPROCESS_WRITE_BIT_EXT) : VK_ACCESS_NONE;               break;
        case RESOURCE_STATE_ACCELERATION_STRUCTURE:         accessFlags = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;   break;     // 删compute三元式——图形队列上AS屏障曾映射ACCESS_NONE=纯执行屏障零内存可见性，AS跨队列/跨帧内存依赖从未真正建立（多队列×恒BUILD TDR案主嫌；图形队列AS_READ|AS_WRITE完全合法）
        default:                                            LOG_FATAL("Unsupported resource state!");
        }
        return accessFlags;
    }

    static VkImageLayout ResourceStateToImageLayout(RHIResourceState state)
    {   
        // 各个资源状态决定了布局，作为src和dst是一致的
        VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
        switch (state) {
        case RESOURCE_STATE_UNDEFINED:                      layout = VK_IMAGE_LAYOUT_UNDEFINED;                         break;     
        case RESOURCE_STATE_COMMON:                         layout = VK_IMAGE_LAYOUT_GENERAL;                           break;       
        case RESOURCE_STATE_TRANSFER_SRC:                   layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;              break;
        case RESOURCE_STATE_TRANSFER_DST:                   layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;              break;
        case RESOURCE_STATE_COLOR_ATTACHMENT:               layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;          break;
        case RESOURCE_STATE_DEPTH_STENCIL_ATTACHMENT:       layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;  break; 
        case RESOURCE_STATE_UNORDERED_ACCESS:               layout = VK_IMAGE_LAYOUT_GENERAL;                           break;  
        case RESOURCE_STATE_SHADER_RESOURCE:                layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;          break;
        case RESOURCE_STATE_PRESENT:                        layout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;                   break;    
        default:                                            LOG_FATAL("Unsupported resource state!");  
        }
        return layout;
    }

    // (状态 + 着色器频率) → 访问掩码 + 布局 + 管线阶段
    // 布局与访问仍完全由状态推导；频率仅细化shader类访问的阶段展开（新RHI流单一入口）
    // buffer专有态(VERTEX/INDEX/INDIRECT/AS)不在ImageLayout覆盖集——组合入口对其跳过布局推导
    static void ResourceStateToBarrierInfo(RHIResourceState state, uint32_t frequency, VkQueueFlags queueFlags,
        VkAccessFlags& outAccess, VkImageLayout& outLayout, VkPipelineStageFlags& outStages)
    {
        outAccess  = ResourceStateToAccessFlags(state, queueFlags);
        switch (state)
        {
        case RESOURCE_STATE_VERTEX_BUFFER:
        case RESOURCE_STATE_INDEX_BUFFER:
        case RESOURCE_STATE_INDIRECT_ARGUMENT:
        case RESOURCE_STATE_ACCELERATION_STRUCTURE:
            outLayout = VK_IMAGE_LAYOUT_UNDEFINED;     // buffer专有态:无布局概念
            break;
        default:
            outLayout = ResourceStateToImageLayout(state);  // 纹理可达态照常推导
            break;
        }
        outStages  = AccessFlagsToPipelineStageFlags(outAccess, queueFlags, frequency);
    }

	static uint32_t MultiviewCountToBitmask(uint32_t multiviewCount)
	{
		uint32_t bitmask = 0;
		for (uint32_t i = 0; i < multiviewCount; ++i) {
			bitmask |= (1 << i);
		}
		return bitmask;
	}

    // access → stage，并裁剪到录制队列族支持的stage集合
    // 非图形族上使用其不支持的stage是未定义行为（如transfer族命令缓冲带COMPUTE_SHADER、compute族带COLOR_ATTACHMENT_OUTPUT）
    // compute族保留compute/RT/AS_BUILD/transfer/host；transfer族仅transfer/host
    // 频率感知阶段展开：shader类访问位（UNIFORM/SHADER_READ/SHADER_WRITE）按frequency精确展开，其余access位不变；
    // frequency=SHADER_FREQUENCY_ALL=旧实现（按队列族宽展开），默认参零行为变化
    static VkPipelineStageFlags AccessFlagsToPipelineStageFlags(VkAccessFlags accessFlags, VkQueueFlags queueFlags, uint32_t frequency = SHADER_FREQUENCY_ALL)
    {
        // 根据所有的accessFlags来分析涉及到的stage阶段 参考Sakura
        const bool graphics = (queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0;
        const bool compute  = graphics || (queueFlags & VK_QUEUE_COMPUTE_BIT) != 0;

        VkPipelineStageFlags flags = 0;

        if(graphics && (accessFlags & VK_ACCESS_INDIRECT_COMMAND_READ_BIT))             flags |=    VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT;                    // 0x00000002

        // 命令预处理阶段（stream/count读+preprocess读写，随INDIRECT_ARGUMENT叠加位进来）
        if(accessFlags & (  VK_ACCESS_COMMAND_PREPROCESS_READ_BIT_EXT |
                            VK_ACCESS_COMMAND_PREPROCESS_WRITE_BIT_EXT))                flags |=    VK_PIPELINE_STAGE_COMMAND_PREPROCESS_BIT_EXT;           // 0x00020000

        if(graphics && (accessFlags & (  VK_ACCESS_INDEX_READ_BIT |
                                         VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT)))          flags |=    VK_PIPELINE_STAGE_VERTEX_INPUT_BIT;                     // 0x00000004

        if(accessFlags & (  VK_ACCESS_UNIFORM_READ_BIT |
                            VK_ACCESS_SHADER_READ_BIT |
                            VK_ACCESS_SHADER_WRITE_BIT))
        {
            if(frequency == SHADER_FREQUENCY_ALL)
            {
                // 无频率信息：按该队列族可能执行shader的全部stage宽展开（旧路径，逐位与旧实现一致）
                if(graphics)    flags |=    VK_PIPELINE_STAGE_VERTEX_SHADER_BIT |                   // 0x00000008
                                            VK_PIPELINE_STAGE_TESSELLATION_CONTROL_SHADER_BIT |     // 0x00000010
                                            VK_PIPELINE_STAGE_TESSELLATION_EVALUATION_SHADER_BIT |  // 0x00000020
                                            VK_PIPELINE_STAGE_GEOMETRY_SHADER_BIT |                 // 0x00000040
                                            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;                  // 0x00000080
                if(compute)     flags |=    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |                  // 0x00000800
                                            VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR;           // 0x00200000
            }
            else
            {
                // 频率感知：按frequency精确展开，再按队列族门控——
                // 图形族天然支持图形+compute+RT全部shader stage；纯compute族只保留compute/RT
                // VkShaderStageFlagBits与VkPipelineStageFlagBits
                // 数值不同位域（VERTEX=0x1 vs VERTEX_SHADER=0x8），混用=乱码stage
                VkPipelineStageFlags stages = ShaderFrequencyToVkPipelineStageFlags(frequency);
                if(graphics)                    flags |= stages;
                else if(compute)                flags |= stages & (VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
                                                                   VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR);
            }
        }

        if(graphics && (accessFlags &   VK_ACCESS_INPUT_ATTACHMENT_READ_BIT))            flags |=    VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;                  // 0x00000080

        if(graphics && (accessFlags & ( VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                                        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT)))  flags |=    VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |            // 0x00000100
                                                                                        VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;              // 0x00000200

        if(graphics && (accessFlags & ( VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                                        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT)))          flags |=    VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;          // 0x00000400

        if(accessFlags & (  VK_ACCESS_TRANSFER_READ_BIT |
                            VK_ACCESS_TRANSFER_WRITE_BIT))                              flags |=    VK_PIPELINE_STAGE_TRANSFER_BIT;                         // 0x00001000

        if(accessFlags & (  VK_ACCESS_HOST_READ_BIT |
                            VK_ACCESS_HOST_WRITE_BIT))                                  flags |=    VK_PIPELINE_STAGE_HOST_BIT;                             // 0x00004000

        // AS构建/读取：写侧必须含构建阶段，否则屏障的srcStage落在TOP_OF_PIPE等不到构建写
        if(compute && (accessFlags & VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR))   flags |=    VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
        if(compute && (accessFlags & VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR))    flags |=    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
                                                                                        VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR;

        if(flags == 0)
        {
            // access为0沿用TOP_OF_PIPE；access非0但stage全被队列能力裁掉时回落到该族的自然stage
            flags = (accessFlags == 0) ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT
                 : compute ? VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT
                           : VK_PIPELINE_STAGE_TRANSFER_BIT;
        }
        return flags;
    }

    static void SetPipelineDebugName(VkDevice device, VkPipeline pipeline, const std::string& name)
    {
        if (name.empty()) return;
        VkDebugUtilsObjectNameInfoEXT nameInfo = {};
        nameInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT;
        nameInfo.objectType = VK_OBJECT_TYPE_PIPELINE;
        nameInfo.objectHandle = (uint64_t)pipeline;
        nameInfo.pObjectName = name.c_str();
        vkSetDebugUtilsObjectNameEXT(device, &nameInfo);
    }

    static void DumpPipelineExecutableInfo(VkDevice device, VkPipeline pipeline, const char* kind, const std::string& name, const std::string& extra = "")
    {
        VkPipelineInfoKHR pipelineInfo = {};
        pipelineInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_INFO_KHR;
        pipelineInfo.pipeline = pipeline;

        uint32_t count = 0;
        if (vkGetPipelineExecutablePropertiesKHR(device, &pipelineInfo, &count, nullptr) != VK_SUCCESS || count == 0) return;
        std::vector<VkPipelineExecutablePropertiesKHR> props(count);
        for (auto& prop : props) prop.sType = VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_PROPERTIES_KHR;
        if (vkGetPipelineExecutablePropertiesKHR(device, &pipelineInfo, &count, props.data()) != VK_SUCCESS) return;

        for (uint32_t i = 0; i < count; i++)
        {
            VkPipelineExecutableInfoKHR executableInfo = {};
            executableInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_INFO_KHR;
            executableInfo.pipeline = pipeline;
            executableInfo.executableIndex = i;

            uint32_t statCount = 0;
            if (vkGetPipelineExecutableStatisticsKHR(device, &executableInfo, &statCount, nullptr) != VK_SUCCESS || statCount == 0) continue;
            std::vector<VkPipelineExecutableStatisticKHR> stats(statCount);
            for (auto& stat : stats) stat.sType = VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_STATISTIC_KHR;
            if (vkGetPipelineExecutableStatisticsKHR(device, &executableInfo, &statCount, stats.data()) != VK_SUCCESS) continue;

            std::string line = std::string("[PipelineStats] ") + kind + " '" + name + "'" + (extra.empty() ? "" : " " + extra)
                + " exe" + std::to_string(i) + " '" + props[i].name + "':";
            char val[64];
            for (auto& stat : stats)
            {
                switch (stat.format)
                {
                case VK_PIPELINE_EXECUTABLE_STATISTIC_FORMAT_BOOL32_KHR:  snprintf(val, sizeof(val), "%s", stat.value.b32 ? "true" : "false"); break;
                case VK_PIPELINE_EXECUTABLE_STATISTIC_FORMAT_INT64_KHR:   snprintf(val, sizeof(val), "%lld", (long long)stat.value.i64); break;
                case VK_PIPELINE_EXECUTABLE_STATISTIC_FORMAT_UINT64_KHR:  snprintf(val, sizeof(val), "%llu", (unsigned long long)stat.value.u64); break;
                case VK_PIPELINE_EXECUTABLE_STATISTIC_FORMAT_FLOAT64_KHR: snprintf(val, sizeof(val), "%.3f", stat.value.f64); break;
                default:                                                  snprintf(val, sizeof(val), "%llx", (unsigned long long)stat.value.u64); break;
                }
                line += std::string(" ") + stat.name + "=" + val;
            }
            printf("%s\n", line.c_str());
        }
    }


    static int32_t pickFamily(const std::vector<VkQueueFamilyProperties>& queueFamilyProperties, std::vector<int32_t>& freeCounts,
        VkQueueFlags require, VkQueueFlags avoidMask = 0, int32_t avoidFamily = int32_t(-1))
    {
        int32_t best = -1;
        for (int32_t i = 0; i < static_cast<int32_t>(queueFamilyProperties.size()); i++)
        {
            const VkQueueFamilyProperties& family = queueFamilyProperties[i];
            if (!(family.queueFlags & require)) continue;
            if (freeCounts[i] <= 0) continue;
            if (avoidFamily == i) continue;
            if (avoidMask && (family.queueFlags & avoidMask)) continue;
            if (best < 0 || freeCounts[i] > freeCounts[best]) best = i;
        }
        if (best >= 0)
            freeCounts[best] = std::max(0, freeCounts[best] - MAX_QUEUE_CNT);
        return best;
    }

    static VkPipelineStageFlags ShaderFrequencyToVkPipelineStageFlags(uint32_t frequency)
    {
        VkPipelineStageFlags stageFlags = 0;
        if(frequency & SHADER_FREQUENCY_COMPUTE)      stageFlags |= VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
        if(frequency & SHADER_FREQUENCY_VERTEX)       stageFlags |= VK_PIPELINE_STAGE_VERTEX_SHADER_BIT;
        if(frequency & SHADER_FREQUENCY_FRAGMENT)     stageFlags |= VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        if(frequency & SHADER_FREQUENCY_GEOMETRY)     stageFlags |= VK_PIPELINE_STAGE_GEOMETRY_SHADER_BIT;
        if(frequency & (SHADER_FREQUENCY_RAY_GEN |
                        SHADER_FREQUENCY_CLOSEST_HIT |
                        SHADER_FREQUENCY_RAY_MISS |
                        SHADER_FREQUENCY_INTERSECTION |
                        SHADER_FREQUENCY_ANY_HIT))    stageFlags |= VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR;
        if(frequency & SHADER_FREQUENCY_MESH)         stageFlags |= VK_PIPELINE_STAGE_MESH_SHADER_BIT_EXT;
        return stageFlags;
    }

    static VkShaderStageFlags ShaderFrequencyToVkStageFlags(ShaderFrequency frequency)
    {
        VkShaderStageFlags stageFlags = 0;
        if(frequency & SHADER_FREQUENCY_COMPUTE)        stageFlags |= VK_SHADER_STAGE_COMPUTE_BIT;
        if(frequency & SHADER_FREQUENCY_VERTEX)         stageFlags |= VK_SHADER_STAGE_VERTEX_BIT;
        if(frequency & SHADER_FREQUENCY_FRAGMENT)       stageFlags |= VK_SHADER_STAGE_FRAGMENT_BIT;
        if(frequency & SHADER_FREQUENCY_GEOMETRY)       stageFlags |= VK_SHADER_STAGE_GEOMETRY_BIT;
        if(frequency & SHADER_FREQUENCY_RAY_GEN)        stageFlags |= VK_SHADER_STAGE_RAYGEN_BIT_KHR;
        if(frequency & SHADER_FREQUENCY_CLOSEST_HIT)    stageFlags |= VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR;
        if(frequency & SHADER_FREQUENCY_RAY_MISS)       stageFlags |= VK_SHADER_STAGE_MISS_BIT_KHR;
        if(frequency & SHADER_FREQUENCY_INTERSECTION)   stageFlags |= VK_SHADER_STAGE_INTERSECTION_BIT_KHR;
        if(frequency & SHADER_FREQUENCY_ANY_HIT)        stageFlags |= VK_SHADER_STAGE_ANY_HIT_BIT_KHR;
        if(frequency & SHADER_FREQUENCY_MESH)           stageFlags |= VK_SHADER_STAGE_MESH_BIT_EXT;
        return stageFlags;
    }

    static VkShaderStageFlagBits ShaderFrequencyToVkStageFlagBits(ShaderFrequency frequency)
    {
        if(frequency & SHADER_FREQUENCY_COMPUTE)        return VK_SHADER_STAGE_COMPUTE_BIT;
        if(frequency & SHADER_FREQUENCY_VERTEX)         return VK_SHADER_STAGE_VERTEX_BIT;
        if(frequency & SHADER_FREQUENCY_FRAGMENT)       return VK_SHADER_STAGE_FRAGMENT_BIT;
        if(frequency & SHADER_FREQUENCY_GEOMETRY)       return VK_SHADER_STAGE_GEOMETRY_BIT;
        if(frequency & SHADER_FREQUENCY_RAY_GEN)        return VK_SHADER_STAGE_RAYGEN_BIT_KHR;
        if(frequency & SHADER_FREQUENCY_CLOSEST_HIT)    return VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR;
        if(frequency & SHADER_FREQUENCY_RAY_MISS)       return VK_SHADER_STAGE_MISS_BIT_KHR;
        if(frequency & SHADER_FREQUENCY_INTERSECTION)   return VK_SHADER_STAGE_INTERSECTION_BIT_KHR;
        if(frequency & SHADER_FREQUENCY_ANY_HIT)        return VK_SHADER_STAGE_ANY_HIT_BIT_KHR;
        if(frequency & SHADER_FREQUENCY_MESH)           return VK_SHADER_STAGE_MESH_BIT_EXT;
        LOG_FATAL("Unsupported frequency!");      return VK_SHADER_STAGE_ALL;
    }

    // RHI token表→Vk文法直译（DGC IndirectCommandsLayout创建用）。三个data子结构由调用方持有：
    // vkTokens[].data.pXxx指进它们，vkCreateIndirectCommandsLayoutEXT调用期间必须valid
    // （12-06规范核实：host-synchronization默认契约=调用期间valid即可，规范无保留注记）。
    static void DgcTokensToVk(const RHIDgcExecutionInfo& info,
                              VkIndirectCommandsLayoutTokenEXT(&vkTokens)[RHI_DGC_MAX_TOKEN_COUNT],
                              VkIndirectCommandsExecutionSetTokenEXT& execToken,
                              VkIndirectCommandsPushConstantTokenEXT& pushToken,
                              VkIndirectCommandsIndexBufferTokenEXT& ibToken)
    {
        for (uint32_t i = 0; i < info.tokenCount; i++)
        {
            const RHIDgcToken& token = info.tokens[i];
            vkTokens[i] = {VK_STRUCTURE_TYPE_INDIRECT_COMMANDS_LAYOUT_TOKEN_EXT};
            vkTokens[i].offset = token.streamOffset;
            switch (token.type)
            {
            case RHI_DGC_TOKEN_EXECUTION_SET:
                vkTokens[i].type = VK_INDIRECT_COMMANDS_TOKEN_TYPE_EXECUTION_SET_EXT;
                execToken = {VK_INDIRECT_EXECUTION_SET_INFO_TYPE_PIPELINES_EXT,
                             ShaderFrequencyToVkStageFlags(token.stageFlags)};
                vkTokens[i].data.pExecutionSet = &execToken;
                break;
            case RHI_DGC_TOKEN_PUSH_CONSTANT:
                vkTokens[i].type = VK_INDIRECT_COMMANDS_TOKEN_TYPE_PUSH_CONSTANT_EXT;
                pushToken = {{ShaderFrequencyToVkStageFlags(token.stageFlags), token.pushOffset, token.pushSize}};
                vkTokens[i].data.pPushConstant = &pushToken;
                break;
            case RHI_DGC_TOKEN_INDEX_BUFFER:
                vkTokens[i].type = VK_INDIRECT_COMMANDS_TOKEN_TYPE_INDEX_BUFFER_EXT;
                ibToken = {VK_INDIRECT_COMMANDS_INPUT_MODE_VULKAN_INDEX_BUFFER_EXT};
                vkTokens[i].data.pIndexBuffer = &ibToken;
                break;
            case RHI_DGC_TOKEN_DRAW:
                vkTokens[i].type = VK_INDIRECT_COMMANDS_TOKEN_TYPE_DRAW_EXT;
                break;
            case RHI_DGC_TOKEN_DRAW_INDEXED:
                vkTokens[i].type = VK_INDIRECT_COMMANDS_TOKEN_TYPE_DRAW_INDEXED_EXT;
                break;
            }
        }
    }

    static VkPrimitiveTopology PrimitiveTypeToVk(PrimitiveType primitiveType)
    {
        VkPrimitiveTopology topology;
        switch (primitiveType) {
        case PRIMITIVE_TYPE_TRIANGLE_LIST:      topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;     break;
        case PRIMITIVE_TYPE_TRIANGLE_STRIP:     topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;    break;
        case PRIMITIVE_TYPE_LINE_LIST:          topology = VK_PRIMITIVE_TOPOLOGY_LINE_LIST;         break;
        case PRIMITIVE_TYPE_POINT_LIST:         topology = VK_PRIMITIVE_TOPOLOGY_POINT_LIST;        break;
        default:                                LOG_FATAL("Unsupported primitive type!");
        }

        return topology;
    }

    static VkPolygonMode FillModeToVk(RasterizerFillMode fillMode)
    {
        VkPolygonMode mode;
        switch (fillMode) {
        case FILL_MODE_POINT:           mode = VK_POLYGON_MODE_POINT;   break;
        case FILL_MODE_WIREFRAME:       mode = VK_POLYGON_MODE_LINE;    break;
        case FILL_MODE_SOLID:           mode = VK_POLYGON_MODE_FILL;    break;
        default:                        LOG_FATAL("Unsupported fill mode!");
        }

        return mode;
    }

    static VkCullModeFlags CullModeToVk(RasterizerCullMode cullMode)
    {
        VkCullModeFlags mode;
        switch (cullMode) {
        case CULL_MODE_NONE:        mode = VK_CULL_MODE_NONE;           break;
        case CULL_MODE_FRONT:       mode = VK_CULL_MODE_FRONT_BIT;      break;  // 逆时针为正面
        case CULL_MODE_BACK:        mode = VK_CULL_MODE_BACK_BIT;       break;  
        default:                    LOG_FATAL("Unsupported cull mode!");
        }

        return mode;
    }

    static VkBlendOp BlendOpToVk(BlendOp blendOp)
    {
        VkBlendOp op;
        switch (blendOp) {
        case BLEND_OP_ADD:                  op = VK_BLEND_OP_ADD;                   break;
        case BLEND_OP_SUBTRACT:             op = VK_BLEND_OP_SUBTRACT;              break;
        case BLEND_OP_REVERSE_SUBTRACT:     op = VK_BLEND_OP_REVERSE_SUBTRACT;      break;
        case BLEND_OP_MIN:                  op = VK_BLEND_OP_MIN;                   break;
        case BLEND_OP_MAX:                  op = VK_BLEND_OP_MAX;                   break;
        default:                            LOG_FATAL("Unsupported blend op!");
        }

        return op;
    }

    static VkBlendFactor BlendFactorToVk(BlendFactor blendFactor)
    {
        VkBlendFactor factor;
        switch (blendFactor) {
        case BLEND_FACTOR_ZERO:                         factor = VK_BLEND_FACTOR_ZERO;                          break;
        case BLEND_FACTOR_ONE:                          factor = VK_BLEND_FACTOR_ONE;                           break;
        case BLEND_FACTOR_SRC_COLOR:                    factor = VK_BLEND_FACTOR_SRC_COLOR;                     break;
        case BLEND_FACTOR_ONE_MINUS_SRC_COLOR:          factor = VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;           break;
        case BLEND_FACTOR_DST_COLOR:                    factor = VK_BLEND_FACTOR_DST_COLOR;                     break;
        case BLEND_FACTOR_ONE_MINUS_DST_COLOR:          factor = VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;           break;
        case BLEND_FACTOR_SRC_ALPHA:                    factor = VK_BLEND_FACTOR_SRC_ALPHA;                     break;
        case BLEND_FACTOR_ONE_MINUS_SRC_ALPHA:          factor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;           break;
        case BLEND_FACTOR_DST_ALPHA:                    factor = VK_BLEND_FACTOR_DST_ALPHA;                     break;
        case BLEND_FACTOR_ONE_MINUS_DST_ALPHA:          factor = VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;           break;
        case BLEND_FACTOR_SRC_ALPHA_SATURATE:           factor = VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;            break;
        case BLEND_FACTOR_CONSTANT_COLOR:               factor = VK_BLEND_FACTOR_CONSTANT_COLOR;                break;
        case BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR:     factor = VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR;      break;              
        default:                                        LOG_FATAL("Unsupported blend factor!");
        }

        return factor;
    }

    static VkRenderingFlags RenderingFlagsToVk(RenderingFlags flags)
    {
        VkRenderingFlags vkFlags = 0;
        if (flags & RENDERING_CONTENTS_SECONDARY_COMMAND_BUFFERS) vkFlags |= VK_RENDERING_CONTENTS_SECONDARY_COMMAND_BUFFERS_BIT;
        if (flags & RENDERING_SUSPENDING) vkFlags |= VK_RENDERING_SUSPENDING_BIT;
        if (flags & RENDERING_RESUMING) vkFlags |= VK_RENDERING_RESUMING_BIT;
        return vkFlags;
    }

    static VkColorComponentFlags ColorWriteMaskToVk(ColorWriteMasks mask)
    {
        VkColorComponentFlags flags = 0;
        if(mask & COLOR_MASK_RED)       flags |= VK_COLOR_COMPONENT_R_BIT;
        if(mask & COLOR_MASK_GREEN)     flags |= VK_COLOR_COMPONENT_G_BIT;
        if(mask & COLOR_MASK_BLUE)      flags |= VK_COLOR_COMPONENT_B_BIT;
        if(mask & COLOR_MASK_ALPHA)     flags |= VK_COLOR_COMPONENT_A_BIT;
        return flags;
    }

    static VkAttachmentLoadOp AttachmentLoadOpToVk(AttachmentLoadOp loadOp)
    {
        VkAttachmentLoadOp op;
        switch (loadOp) {
        case ATTACHMENT_LOAD_OP_LOAD:           op = VK_ATTACHMENT_LOAD_OP_LOAD;        break;
        case ATTACHMENT_LOAD_OP_CLEAR:          op = VK_ATTACHMENT_LOAD_OP_CLEAR;       break;
        case ATTACHMENT_LOAD_OP_DONT_CARE:      op = VK_ATTACHMENT_LOAD_OP_DONT_CARE;   break;
        default:                                LOG_FATAL("Unsupported attachment load op!");
        }

        return op;
    }

	static VkResolveModeFlagBits ResolveModeToVk(ResolveMode resolveMode)
	{
		VkResolveModeFlagBits mode;
		switch (resolveMode) {
		case ResolveMode::RESOLVE_MODE_SAMPLE_ZERO:          mode = VK_RESOLVE_MODE_SAMPLE_ZERO_BIT;       break;
		case ResolveMode::RESOLVE_MODE_AVERAGE:              mode = VK_RESOLVE_MODE_AVERAGE_BIT;           break;
		case ResolveMode::RESOLVE_MODE_MIN:                  mode = VK_RESOLVE_MODE_MIN_BIT;               break;
		case ResolveMode::RESOLVE_MODE_MAX:                  mode = VK_RESOLVE_MODE_MAX_BIT;               break;
		default:                                LOG_FATAL("Unsupported resolve mode!");
		}
		return mode;
	}

    static VkAttachmentStoreOp AttachmentStoreOpToVk(AttachmentStoreOp storeOp)
    {
        VkAttachmentStoreOp op;
        switch (storeOp) {
        case ATTACHMENT_STORE_OP_STORE:          op = VK_ATTACHMENT_STORE_OP_STORE;       break;
        case ATTACHMENT_STORE_OP_DONT_CARE:      op = VK_ATTACHMENT_STORE_OP_DONT_CARE;   break;
        default:                                 LOG_FATAL("Unsupported attachment store op!");
        }

        return op;
    }

    static VkExtent2D ExtentToVk(const Extent2D& extent)
    {
        return VkExtent2D(extent.width, extent.height); 
    }

    static VkExtent3D ExtentToVk(const Extent3D& extent)
    {
        return VkExtent3D(extent.width, extent.height, extent.depth); 
    }

    static VkImageSubresourceRange SubresourceToVk(const TextureSubresourceRange& subresource)
    {

        return VkImageSubresourceRange(
            TextureAspectToVk(subresource.aspect), 
            subresource.baseMipLevel,
            subresource.levelCount,
            subresource.baseArrayLayer,
            subresource.layerCount); 
    }

    static VkImageSubresourceLayers SubresourceToVk(const TextureSubresourceLayers& subresource)
    {
        return VkImageSubresourceLayers(
            TextureAspectToVk(subresource.aspect), 
            subresource.mipLevel,
            subresource.baseArrayLayer,
            subresource.layerCount); 
    }

    // ===== 启动期绑定布局校验=====
    // shader反射声明 vs 根签名AddEntry布局 对拍（管线创建时调用一次）
    // 防"绑定乱象"类的存量bug：镜像枚举漂移（C++的AddEntry与glsl声明不一致）、漏加AddEntry、
    // PC stage掩码不覆盖实际使用它的shader stage
    // 只检查shader->RS方向（shader用到的必须在RS里声明且兼容）；
    // RS->shader方向不查（拼了per-frame RS但只消费其中几个槽是合法常态）
    // 返回值：false=有违例（违例已逐行LOG_FATAL）

    // 类型族：反射得到的ResourceType与AddEntry声明的ResourceType不是一一对应的
    // （GLSL的readonly buffer反射仍是STORAGE_BUFFER→RW_BUFFER；textureCube反射是SAMPLED_IMAGE→TEXTURE），
    // 按族匹配，族内混用是历史惯例，跨族才是布局错误
    enum TypeFamily
    {
        FAMILY_NONE,
        FAMILY_SAMPLER,
        FAMILY_SAMPLED_IMAGE,
        FAMILY_STORAGE_IMAGE,
        FAMILY_SSBO,
        FAMILY_UBO,
        FAMILY_COMBINED_IMAGE_SAMPLER,
        FAMILY_TEXEL_BUFFER,
        FAMILY_RW_TEXEL_BUFFER,
        FAMILY_ACCELERATION_STRUCTURE,
    };

    static TypeFamily GetTypeFamily(ResourceType type)
    {
        if(type == RESOURCE_TYPE_SAMPLER)                                        return FAMILY_SAMPLER;
        if(type == RESOURCE_TYPE_TEXTURE || type == RESOURCE_TYPE_TEXTURE_CUBE)  return FAMILY_SAMPLED_IMAGE;
        if(type == RESOURCE_TYPE_RW_TEXTURE)                                     return FAMILY_STORAGE_IMAGE;
        if(type == RESOURCE_TYPE_BUFFER || type == RESOURCE_TYPE_RW_BUFFER)      return FAMILY_SSBO;
        if(type == RESOURCE_TYPE_UNIFORM_BUFFER)                                 return FAMILY_UBO;
        if(type == RESOURCE_TYPE_COMBINED_IMAGE_SAMPLER)                         return FAMILY_COMBINED_IMAGE_SAMPLER;
        if(type == RESOURCE_TYPE_TEXEL_BUFFER)                                   return FAMILY_TEXEL_BUFFER;
        if(type == RESOURCE_TYPE_RW_TEXEL_BUFFER)                                return FAMILY_RW_TEXEL_BUFFER;
        if(type == RESOURCE_TYPE_RAY_TRACING)                                    return FAMILY_ACCELERATION_STRUCTURE;
        return FAMILY_NONE;
    }

    static const char* TypeFamilyName(TypeFamily family)
    {
        switch(family)
        {
        case FAMILY_SAMPLER:                    return "SAMPLER";
        case FAMILY_SAMPLED_IMAGE:              return "SAMPLED_IMAGE(texture)";
        case FAMILY_STORAGE_IMAGE:              return "STORAGE_IMAGE(rw texture)";
        case FAMILY_SSBO:                       return "SSBO(buffer)";
        case FAMILY_UBO:                        return "UBO(uniform buffer)";
        case FAMILY_COMBINED_IMAGE_SAMPLER:     return "COMBINED_IMAGE_SAMPLER";
        case FAMILY_TEXEL_BUFFER:               return "TEXEL_BUFFER";
        case FAMILY_RW_TEXEL_BUFFER:            return "RW_TEXEL_BUFFER";
        case FAMILY_ACCELERATION_STRUCTURE:     return "ACCELERATION_STRUCTURE(tlas)";
        default:                                return "NONE";
        }
    }

    static bool ValidatePipelineBindings(const std::string& pipelineName, const std::vector<RHIShaderRef>& shaders, const RHIRootSignatureRef& rootSignature)
    {
        if (rootSignature == nullptr) return true;    // TestTriangle等无签名管线

        const RHIRootSignatureInfo& rsInfo = rootSignature->GetInfo();
        const std::vector<ShaderResourceEntry>& rsEntries = rsInfo.GetEntries();
        std::vector<std::string> violations;

        // 管线使用的每一个shader
        for (const RHIShaderRef& shader : shaders)
        {
            if (shader == nullptr) continue;
            const ShaderReflectInfo& reflect = shader->GetReflectInfo();
            const std::string& shaderName = shader->GetInfo().debugName;

            // 反射得到的entity
            for (const ShaderResourceEntry& used : reflect.resources)
            {
                // 共享include常带来"声明但未静态使用"的绑定（如nrd/common.glsl的G_BUFFER_DEPTH对combine），
                // Vulkan不要求未使用绑定有后备，跳过
                if (!used.used) continue;

                // 1. shader声明的每个绑定，根签名里必须有同(set,binding)的entry
                const ShaderResourceEntry* declared = nullptr;
                for (const ShaderResourceEntry& entry : rsEntries)
                    if (entry.set == used.set && entry.binding == used.binding) { declared = &entry; break; }

                if (declared == nullptr)
                {
                    violations.push_back("[" + pipelineName + "] shader '" + shaderName + "' set=" +
                        std::to_string(used.set) + " binding=" + std::to_string(used.binding) + " 无对应AddEntry");
                    continue;
                }

                // 2. 类型族必须一致
                if (GetTypeFamily(declared->type) != GetTypeFamily(used.type))
                {
                    violations.push_back("[" + pipelineName + "] set=" + std::to_string(used.set) + " binding=" +
                        std::to_string(used.binding) + " 类型不符 RS=" + TypeFamilyName(GetTypeFamily(declared->type)) +
                        " shader=" + TypeFamilyName(GetTypeFamily(used.type)) + " (" + shaderName + ")");
                    continue;
                }

                // 3. RS的entry必须覆盖实际访问它的shader stage
                if ((((uint32_t)declared->frequency) & ((uint32_t)used.frequency)) == 0)
                {
                    violations.push_back("[" + pipelineName + "] set=" + std::to_string(used.set) + " binding=" +
                        std::to_string(used.binding) + " stage掩码不含 '" + shaderName + "'");
                    continue;
                }

                // 4. 数组大小：RS的0=无界池(bindless)；shader的0=runtime数组；否则shader声明数不能超过RS容量
                if (declared->size != 0 && used.size > declared->size)
                {
                    violations.push_back("[" + pipelineName + "] set=" + std::to_string(used.set) + " binding=" +
                        std::to_string(used.binding) + " 数组超容 RS=" + std::to_string(declared->size) +
                        " shader=" + std::to_string(used.size) + " (" + shaderName + ")");
                }
            }

            // 5. push constant：使用PC的shader，其stage必须被某个PC range掩码覆盖且大小足够
            if (reflect.usePushConstant)
            {
                bool covered = false;
                for (const PushConstantInfo& pc : rsInfo.GetPushConstants())
                    if ((((uint32_t)pc.frequency) & ((uint32_t)reflect.frequency)) != 0 && pc.size >= reflect.pushConstantSize)
                    {
                        covered = true; break;
                    }

                if (!covered)
                {
                    violations.push_back("[" + pipelineName + "] shader '" + shaderName + "' PC未覆盖(size=" +
                        std::to_string(reflect.pushConstantSize) + ")");
                }
            }
        }

        for (const std::string& v : violations)
            LOG_FATAL("%s", v.c_str());
        return violations.empty();
    }
};


// https://www.reddit.com/r/vulkan/comments/kjzkqi/what_is_the_reason_we_reference_render_pass_in/
// https://community.khronos.org/t/question-about-vulkan-renderpass-settings/109627

// https://registry.khronos.org/vulkan/specs/1.3-extensions/html/chap8.html#renderpass-compatibility
// render pass的兼容性：
// 每个attachment的format和sample count一致，attachment的数组长度一致
// attachment的image layout可以不一致，load 和 store operations可以不一致，
// subpass可以不一致？

typedef struct VulkanRenderPassAttachments 
{
	std::vector<VkAttachmentDescription> colorAttachments;
	VkAttachmentDescription depthStencilAttachment = {};

    uint32_t viewMask = 0b00000000;  // for multiview
	
} VulkanRenderPassAttachments;

