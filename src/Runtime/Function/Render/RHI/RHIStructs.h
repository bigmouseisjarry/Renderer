#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

#define MAX_QUEUE_CNT 3					//每个队列族的最大队列数目
#define RHI_QUEUE_FAMILY_IGNORED 0xFFFFFFFF	//无队列族归属（映射到VK_QUEUE_FAMILY_IGNORED）
#define MAX_RENDER_TARGETS 8			//允许同时绑定的最大RT数目
#define MAX_SHADER_IN_OUT_VARIABLES 8	//允许着色器最大的输入和输出变量数目
#define MAX_DESCRIPTOR_SETS 8			//允许绑定的最大描述符集数目

// CommandContext与命令缓冲区处于一对一的关系（录制侧单位）
using RHICommandContextImmediateRef = std::shared_ptr<class RHICommandContextImmediate> ;
using RHICommandContextRef = std::shared_ptr<class RHICommandContext> ;

// CommandList与CommandContext处于一对一的关系（录制侧单位）。
// 注意：这只是录制的粒度——提交以RHIQueueSubmitBatch为单位（0..N个列表 + 显式目标队列），
// 与一对一关系无关，队列归属不再从list/context/pool隐式推导
using RHICommandListRef = std::shared_ptr<class RHICommandList>;
using RHICommandListImmediateRef = std::shared_ptr<class RHICommandListImmediate>;

using RHIBackendRef = std::shared_ptr<class RHIBackend> ;
using RHIResourceRef = std::shared_ptr<class RHIResource> ;
using RHIBufferRef = std::shared_ptr<class RHIBuffer> ;
using RHITextureRef = std::shared_ptr<class RHITexture> ;
using RHIRenderQueryRef = std::shared_ptr<class RHIRenderQuery> ;
using RHITextureViewRef = std::shared_ptr<class RHITextureView> ;
using RHISamplerRef = std::shared_ptr<class RHISampler> ;
using RHIShaderRef = std::shared_ptr<class RHIShader> ;
using RHIShaderBindingTableRef = std::shared_ptr<class RHIShaderBindingTable> ;
using RHITopLevelAccelerationStructureRef = std::shared_ptr<class RHITopLevelAccelerationStructure> ;
using RHIBottomLevelAccelerationStructureRef = std::shared_ptr<class RHIBottomLevelAccelerationStructure> ;
using RHIClusterAccelerationStructurePoolRef = std::shared_ptr<class RHIClusterAccelerationStructurePool> ;	// clasp
using RHIClusterBottomLevelStructureRef = std::shared_ptr<class RHIClusterBottomLevelStructure> ;			// cblas
using RHIDgcExecutionRef = std::shared_ptr<class RHIDgcExecution> ;		// dgcex（DGC资源化
using RHIRootSignatureRef = std::shared_ptr<class RHIRootSignature> ;
using RHIDescriptorSetRef = std::shared_ptr<class RHIDescriptorSet> ;
using RHIGraphicsPipelineRef = std::shared_ptr<class RHIGraphicsPipeline> ;
using RHIComputePipelineRef = std::shared_ptr<class RHIComputePipeline> ;
using RHIRayTracingPipelineRef = std::shared_ptr<class RHIRayTracingPipeline> ;
using RHIQueueRef = std::shared_ptr<class RHIQueue> ;
using RHISurfaceRef = std::shared_ptr<class RHISurface> ;
using RHISwapchainRef = std::shared_ptr<class RHISwapchain> ;

// RHICommandContext 的对象池 + RHICommandList 的工厂
using RHICommandPoolRef = std::shared_ptr<class RHICommandPool> ;

using RHIFenceRef = std::shared_ptr<class RHIFence> ;

using RHISemaphoreRef = std::shared_ptr<class RHISemaphore> ;

enum RHIResourceType : uint32_t	// 此处的倒序也是有效的析构顺序
{
	RHI_BUFFER = 0,
	RHI_TEXTURE,
	RHI_TEXTURE_VIEW,
	RHI_SAMPLER,
	RHI_SHADER,
	RHI_SHADER_BINDING_TABLE,
	RHI_TOP_LEVEL_ACCELERATION_STRUCTURE,
	RHI_BOTTOM_LEVEL_ACCELERATION_STRUCTURE,
	RHI_CLUSTER_ACCELERATION_STRUCTURE_POOL,	
	RHI_CLUSTER_BOTTOM_LEVEL_STRUCTURE,			

	RHI_ROOT_SIGNATURE,
	RHI_DESCRIPTOR_SET,
	
	RHI_GRAPHICS_PIPELINE,
	RHI_COMPUTE_PIPELINE,
	RHI_RAY_TRACING_PIPELINE,
	RHI_DGC_EXECUTION,		

	RHI_QUEUE,
	RHI_SURFACE,
	RHI_SWAPCHAIN,
	RHI_COMMAND_POOL,
	RHI_COMMAND_CONTEXT,
	RHI_COMMAND_CONTEXT_IMMEDIATE,
	RHI_FENCE,
	RHI_SEMAPHORE,
	RHI_RENDER_QUERY,

	RHI_RESOURCE_TYPE_MAX_CNT,	//
};

struct RHIRenderQueryInfo
{
	bool enable_gpu_timing = false;                // 逐pass GPU时间戳采集与回读
	uint32_t timing_slot_count = 2;                // 帧槽数,也可以说是最大并行帧数
	uint32_t timing_queue_count = 1;               // 每槽内的队列数（查询池按(槽,队列)二维分区——多队列时各各队列的流索引都从0起）
	uint32_t timing_queries_per_queue = 256;       // 每队列子区间打点上限（须≥该队列每帧pass数）
};

enum QueueType : uint32_t
{
	QUEUE_TYPE_GRAPHICS = 0,
	QUEUE_TYPE_COMPUTE,
	QUEUE_TYPE_TRANSFER,

	QUEUE_TYPE_MAX_ENUM,	//
};

enum MemoryUsage : uint32_t
{
    MEMORY_USAGE_UNKNOWN = 0,
    MEMORY_USAGE_GPU_ONLY = 1,		// 仅GPU使用，在VRAM显存上分配，不可绑定
    MEMORY_USAGE_CPU_ONLY = 2,		// HOST_VISIBLE &&  HOST_COHERENT 及时同步，不需要flush到GPU，GPU可访问但是很慢
    MEMORY_USAGE_CPU_TO_GPU = 3,	// HOST_VISIBLE CPU端uncached，用于CPU端频繁进行数据写入，GPU端对数据进行读取
    MEMORY_USAGE_GPU_TO_CPU = 4,	// HOST_VISIBLE CPU端cached，用于被GPU写入且被CPU读取

    MEMORY_USAGE_MAX_ENUM = 0x7FFFFFFF,		//
};

enum ResourceTypeBits : uint32_t	//资源类型，封装了UsageFlag和DescriptorType，在底层实现做推断
{
	RESOURCE_TYPE_NONE = 0,
	RESOURCE_TYPE_SAMPLER = 1 << 0,
	RESOURCE_TYPE_TEXTURE = 1 << 1,
	RESOURCE_TYPE_RW_TEXTURE = 1 << 2,
	RESOURCE_TYPE_TEXTURE_CUBE = 1 << 3,
	RESOURCE_TYPE_RENDER_TARGET = 1 << 4,
	RESOURCE_TYPE_COMBINED_IMAGE_SAMPLER = 1 << 5,
	RESOURCE_TYPE_BUFFER = 1 << 6,
	RESOURCE_TYPE_RW_BUFFER = 1 << 7,
	RESOURCE_TYPE_UNIFORM_BUFFER = 1 << 8,
	RESOURCE_TYPE_VERTEX_BUFFER = 1 << 9,
	RESOURCE_TYPE_INDEX_BUFFER = 1 << 10,
	RESOURCE_TYPE_INDIRECT_BUFFER = 1 << 11,
	RESOURCE_TYPE_TEXEL_BUFFER = 1 << 12,		// 纹素缓冲区
	RESOURCE_TYPE_RW_TEXEL_BUFFER = 1 << 13,
	RESOURCE_TYPE_RAY_TRACING = 1 << 14,

	RESOURCE_TYPE_MAX_ENUM = 0x7FFFFFFF,
};
using ResourceType = uint32_t;

enum ResourceSharingMode :uint32_t
{
	RESOURCE_SHARING_TYPE_EXCLUSIVE,
	RESOURCE_SHARING_TYPE_CONCURRENT,

	RESOURCE_SHARING_TYPE_MAX_ENUM,
};

enum BufferCreationFlagBits : uint32_t
{
	BUFFER_CREATION_NONE = 0,
	BUFFER_CREATION_PERSISTENT_MAP = 1 << 0,
	BUFFER_CREATION_FORCE_ALIGNMENT = 1 << 1,	// 使用256字节的内存对齐

	BUFFER_CREATION_MAX_ENUM = 0x7FFFFFFF,	//
};
using BufferCreationFlags = uint32_t;

enum TextureCreationFlagBits : uint32_t
{
	TEXTURE_CREATION_NONE = 0,
	TEXTURE_CREATION_FORCE_2D = 1 << 0,
	TEXTURE_CREATION_FORCE_3D = 1 << 1,

	TEXTURE_CREATION_MAX_ENUM = 0x7FFFFFFF,	//
};
using TextureCreationFlags = uint32_t;

enum RHIResourceState : uint32_t	//根据状态来设置对应的barrier做转换以及同步，buffer也有		
{
    RESOURCE_STATE_UNDEFINED = 0,
	RESOURCE_STATE_COMMON,
	RESOURCE_STATE_TRANSFER_SRC,
    RESOURCE_STATE_TRANSFER_DST,
    RESOURCE_STATE_VERTEX_BUFFER,
    RESOURCE_STATE_INDEX_BUFFER,
    RESOURCE_STATE_COLOR_ATTACHMENT,
	RESOURCE_STATE_DEPTH_STENCIL_ATTACHMENT,
    RESOURCE_STATE_UNORDERED_ACCESS,
	RESOURCE_STATE_SHADER_RESOURCE,
    RESOURCE_STATE_INDIRECT_ARGUMENT,
    RESOURCE_STATE_PRESENT,
    RESOURCE_STATE_ACCELERATION_STRUCTURE,

    RESOURCE_STATE_MAX_ENUM,	//
};

enum RHIFormat : uint32_t
{
	FORMAT_UKNOWN = 0,

	FORMAT_R8_SRGB,
	FORMAT_R8G8_SRGB,
	FORMAT_R8G8B8_SRGB,
	FORMAT_R8G8B8A8_SRGB,
	FORMAT_B8G8R8A8_SRGB,

	FORMAT_R16_SFLOAT,
	FORMAT_R16G16_SFLOAT,
	FORMAT_R16G16B16_SFLOAT,
	FORMAT_R16G16B16A16_SFLOAT,
	FORMAT_R32_SFLOAT,
	FORMAT_R32G32_SFLOAT,
	FORMAT_R32G32B32_SFLOAT,
	FORMAT_R32G32B32A32_SFLOAT,

	FORMAT_R8_UNORM,
	FORMAT_R8G8_UNORM,
	FORMAT_R8G8B8_UNORM,
	FORMAT_R8G8B8A8_UNORM,
	FORMAT_R16_UNORM,
	FORMAT_R16G16_UNORM,
	FORMAT_R16G16B16_UNORM,
	FORMAT_R16G16B16A16_UNORM,

	FORMAT_R8_SNORM,
	FORMAT_R8G8_SNORM,
	FORMAT_R8G8B8_SNORM,
	FORMAT_R8G8B8A8_SNORM,
	FORMAT_R16_SNORM,
	FORMAT_R16G16_SNORM,
	FORMAT_R16G16B16_SNORM,
	FORMAT_R16G16B16A16_SNORM,

	FORMAT_R8_UINT,
	FORMAT_R8G8_UINT,
	FORMAT_R8G8B8_UINT,
	FORMAT_R8G8B8A8_UINT,
	FORMAT_R16_UINT,
	FORMAT_R16G16_UINT,
	FORMAT_R16G16B16_UINT,
	FORMAT_R16G16B16A16_UINT,
	FORMAT_R32_UINT,
	FORMAT_R32G32_UINT,
	FORMAT_R32G32B32_UINT,
	FORMAT_R32G32B32A32_UINT,

	FORMAT_R8_SINT,
	FORMAT_R8G8_SINT,
	FORMAT_R8G8B8_SINT,
	FORMAT_R8G8B8A8_SINT,
	FORMAT_R16_SINT,
	FORMAT_R16G16_SINT,
	FORMAT_R16G16B16_SINT,
	FORMAT_R16G16B16A16_SINT,
	FORMAT_R32_SINT,
	FORMAT_R32G32_SINT,
	FORMAT_R32G32B32_SINT,
	FORMAT_R32G32B32A32_SINT,

	FORMAT_D32_SFLOAT, 
	FORMAT_D32_SFLOAT_S8_UINT, 
	FORMAT_D24_UNORM_S8_UINT,

	FORMAT_A2R10G10B10_SNORM,
    FORMAT_A2R10G10B10_UNORM,
    FORMAT_A2R10G10B10_SINT,
    FORMAT_A2R10G10B10_UINT,
    FORMAT_B10G11R11_UFLOAT,
    FORMAT_E5B9G9R9_UFLOAT,

	FORMAT_MAX_ENUM, 	//
};

static uint32_t FormatChanelCounts(RHIFormat format)
{
	switch (format) {
	case FORMAT_R8_SRGB:
	case FORMAT_R16_SFLOAT:
	case FORMAT_R32_SFLOAT:
	case FORMAT_R8_UNORM:
	case FORMAT_R16_UNORM:
	case FORMAT_R8_SNORM:
	case FORMAT_R16_SNORM:
	case FORMAT_R8_UINT:
	case FORMAT_R16_UINT:
	case FORMAT_R32_UINT:
	case FORMAT_R8_SINT:
	case FORMAT_R16_SINT:
	case FORMAT_R32_SINT:
	case FORMAT_D32_SFLOAT:
		return 1;

	case FORMAT_R8G8_SRGB:
	case FORMAT_R16G16_SFLOAT:
	case FORMAT_R32G32_SFLOAT:
	case FORMAT_R8G8_UNORM:
	case FORMAT_R16G16_UNORM:
	case FORMAT_R8G8_SNORM: 
	case FORMAT_R16G16_SNORM:
	case FORMAT_R8G8_UINT:
	case FORMAT_R16G16_UINT:
	case FORMAT_R32G32_UINT:
	case FORMAT_R8G8_SINT:
	case FORMAT_R16G16_SINT:
	case FORMAT_R32G32_SINT:
	case FORMAT_D32_SFLOAT_S8_UINT:
	case FORMAT_D24_UNORM_S8_UINT:
		return 2;

	case FORMAT_R8G8B8_SRGB:
	case FORMAT_R16G16B16_SFLOAT:
	case FORMAT_R32G32B32_SFLOAT:
	case FORMAT_R8G8B8_UNORM:
	case FORMAT_R16G16B16_UNORM:
	case FORMAT_R8G8B8_SNORM:
	case FORMAT_R16G16B16_SNORM:
	case FORMAT_R8G8B8_UINT:
	case FORMAT_R16G16B16_UINT:
	case FORMAT_R32G32B32_UINT:
	case FORMAT_R8G8B8_SINT:
	case FORMAT_R16G16B16_SINT:
	case FORMAT_R32G32B32_SINT:
	case FORMAT_B10G11R11_UFLOAT:
    case FORMAT_E5B9G9R9_UFLOAT:
		return 3;

	case FORMAT_R8G8B8A8_SRGB:
	case FORMAT_B8G8R8A8_SRGB:
	case FORMAT_R16G16B16A16_SFLOAT:     
	case FORMAT_R32G32B32A32_SFLOAT:     
	case FORMAT_R8G8B8A8_UNORM:  
	case FORMAT_R16G16B16A16_UNORM:  
	case FORMAT_R8G8B8A8_SNORM:  
	case FORMAT_R16G16B16A16_SNORM:  
	case FORMAT_R8G8B8A8_UINT:    
	case FORMAT_R16G16B16A16_UINT:
	case FORMAT_R32G32B32A32_UINT:
	case FORMAT_R8G8B8A8_SINT:   
	case FORMAT_R16G16B16A16_SINT:
	case FORMAT_R32G32B32A32_SINT:
	case FORMAT_A2R10G10B10_SNORM:
    case FORMAT_A2R10G10B10_UNORM:
    case FORMAT_A2R10G10B10_SINT:
    case FORMAT_A2R10G10B10_UINT:
		return 4;

	default:  
		return 0;
    }
}
static uint32_t RHIFormatBytesPerPixel(RHIFormat format)
{
	switch (format) {
		// 8-bit per channel
	case FORMAT_R8_UNORM:
	case FORMAT_R8_SNORM:
	case FORMAT_R8_UINT:
	case FORMAT_R8_SINT:
	case FORMAT_R8_SRGB:
		return 1;

		// 16-bit per channel, 1 channel
	case FORMAT_R16_UNORM:
	case FORMAT_R16_SNORM:
	case FORMAT_R16_UINT:
	case FORMAT_R16_SINT:
	case FORMAT_R16_SFLOAT:
		return 2;

		// 2 channels × 8-bit
	case FORMAT_R8G8_UNORM:
	case FORMAT_R8G8_SNORM:
	case FORMAT_R8G8_UINT:
	case FORMAT_R8G8_SINT:
	case FORMAT_R8G8_SRGB:
		return 2;

		// 32-bit single channel
	case FORMAT_R32_SFLOAT:
	case FORMAT_R32_UINT:
	case FORMAT_R32_SINT:
		return 4;

		// 2 channels × 16-bit
	case FORMAT_R16G16_SFLOAT:
	case FORMAT_R16G16_UNORM:
	case FORMAT_R16G16_SNORM:
	case FORMAT_R16G16_UINT:
	case FORMAT_R16G16_SINT:
		return 4;

		// 4 channels × 8-bit
	case FORMAT_R8G8B8A8_UNORM:
	case FORMAT_R8G8B8A8_SNORM:
	case FORMAT_R8G8B8A8_UINT:
	case FORMAT_R8G8B8A8_SINT:
	case FORMAT_R8G8B8A8_SRGB:
	case FORMAT_B8G8R8A8_SRGB:
		return 4;

		// 4 channels × 16-bit
	case FORMAT_R16G16B16A16_SFLOAT:
	case FORMAT_R16G16B16A16_UNORM:
	case FORMAT_R16G16B16A16_SNORM:
	case FORMAT_R16G16B16A16_UINT:
	case FORMAT_R16G16B16A16_SINT:
		return 8;

		// 4 channels × 32-bit
	case FORMAT_R32G32B32A32_SFLOAT:
	case FORMAT_R32G32B32A32_UINT:
	case FORMAT_R32G32B32A32_SINT:
		return 16;

		// 3 channels
	case FORMAT_R8G8B8_UNORM:
	case FORMAT_R8G8B8_SNORM:
	case FORMAT_R8G8B8_UINT:
	case FORMAT_R8G8B8_SINT:
	case FORMAT_R8G8B8_SRGB:
		return 3;
	case FORMAT_R16G16B16_SFLOAT:
	case FORMAT_R16G16B16_UNORM:
	case FORMAT_R16G16B16_SNORM:
	case FORMAT_R16G16B16_UINT:
	case FORMAT_R16G16B16_SINT:
		return 6;
	case FORMAT_R32G32B32_SFLOAT:
	case FORMAT_R32G32B32_UINT:
	case FORMAT_R32G32B32_SINT:
		return 12;

		// Packed formats
	case FORMAT_B10G11R11_UFLOAT:
	case FORMAT_E5B9G9R9_UFLOAT:
	case FORMAT_A2R10G10B10_SNORM:
	case FORMAT_A2R10G10B10_UNORM:
	case FORMAT_A2R10G10B10_SINT:
	case FORMAT_A2R10G10B10_UINT:
		return 4;

		// Depth formats
	case FORMAT_D32_SFLOAT:
		return 4;
	case FORMAT_D32_SFLOAT_S8_UINT:
		return 5;   // 或 8，取决于对齐
	case FORMAT_D24_UNORM_S8_UINT:
		return 4;

		// 2 channels × 32-bit
	case FORMAT_R32G32_SFLOAT:
	case FORMAT_R32G32_UINT:
	case FORMAT_R32G32_SINT:
		return 8;

	default:
		return 0;
	}
}

static bool IsDepthStencilFormat(RHIFormat format)
{
	switch (format) {
	case FORMAT_D32_SFLOAT_S8_UINT:
	case FORMAT_D24_UNORM_S8_UINT:
		return true;
	default:
		return false;
	}
}

static bool IsDepthFormat(RHIFormat format)
{
	switch (format) {
	case FORMAT_D32_SFLOAT:
	case FORMAT_D32_SFLOAT_S8_UINT:
	case FORMAT_D24_UNORM_S8_UINT:
		return true;
	default:
		return false;
	}
}

static bool IsStencilFormat(RHIFormat format)
{
	switch (format) {
	case FORMAT_D32_SFLOAT_S8_UINT:
	case FORMAT_D24_UNORM_S8_UINT:
		return true;
	default:
		return false;
	}
}

static bool IsColorFormat(RHIFormat format)
{
	return !IsDepthFormat(format) && !IsStencilFormat(format);
}

static bool IsRWFormat(RHIFormat format)
{
	switch (format) {
	case FORMAT_D32_SFLOAT:
	case FORMAT_D32_SFLOAT_S8_UINT:
	case FORMAT_D24_UNORM_S8_UINT:
	case FORMAT_R8_SRGB:
	case FORMAT_R8G8_SRGB:
	case FORMAT_R8G8B8_SRGB:
	case FORMAT_R8G8B8A8_SRGB:
	case FORMAT_B8G8R8A8_SRGB:
		return false;
	default:
		return true;
	}
}

enum FilterType  : uint32_t
{
    FILTER_TYPE_NEAREST = 0,
    FILTER_TYPE_LINEAR,

    FILTER_TYPE_MAX_ENUM,	//
};

enum MipMapMode : uint32_t
{
    MIPMAP_MODE_NEAREST = 0,
    MIPMAP_MODE_LINEAR,

    MIPMAP_MODE_MAX_ENUM_BIT,	//
};

enum AddressMode : uint32_t
{
    ADDRESS_MODE_MIRROR,
    ADDRESS_MODE_REPEAT,
    ADDRESS_MODE_CLAMP_TO_EDGE,
    ADDRESS_MODE_CLAMP_TO_BORDER,

    ADDRESS_MODE_MAX_ENUM,	//
};

enum TextureViewType : uint32_t
{
	VIEW_TYPE_UNDEFINED = 0,
	VIEW_TYPE_1D,
    VIEW_TYPE_2D,
    VIEW_TYPE_3D,
    VIEW_TYPE_CUBE,
    VIEW_TYPE_1D_ARRAY,
    VIEW_TYPE_2D_ARRAY,
    VIEW_TYPE_CUBE_ARRAY,

    VIEW_TYPE_MAX_ENUM,		//	
};

enum TextureAspectFlagBits : uint32_t
{
	TEXTURE_ASPECT_NONE = 0,
	TEXTURE_ASPECT_COLOR = 1 << 0,
	TEXTURE_ASPECT_DEPTH = 1 << 1,
	TEXTURE_ASPECT_STENCIL = 1 << 2,

	TEXTURE_ASPECT_DEPTH_STENCIL = TEXTURE_ASPECT_DEPTH | TEXTURE_ASPECT_STENCIL,

	TEXTURE_ASPECT_MAX_ENUM = 0x7FFFFFFF,	//
};
using TextureAspectFlags = uint32_t;

enum ShaderFrequencyBits : uint32_t
{

	SHADER_FREQUENCY_COMPUTE = 1 << 0,
	SHADER_FREQUENCY_VERTEX = 1 << 1,
	SHADER_FREQUENCY_FRAGMENT = 1 << 2,
	SHADER_FREQUENCY_GEOMETRY = 1 << 3,
	SHADER_FREQUENCY_RAY_GEN = 1 << 4,
	SHADER_FREQUENCY_CLOSEST_HIT = 1 << 5,
	SHADER_FREQUENCY_RAY_MISS = 1 << 6,
	SHADER_FREQUENCY_INTERSECTION = 1 << 7,
	SHADER_FREQUENCY_ANY_HIT = 1 << 8,
	SHADER_FREQUENCY_MESH = 1 << 9,

	SHADER_FREQUENCY_GRAPHICS = 	SHADER_FREQUENCY_VERTEX | 
									SHADER_FREQUENCY_FRAGMENT | 
									SHADER_FREQUENCY_GEOMETRY | 
									SHADER_FREQUENCY_MESH,	
	SHADER_FREQUENCY_RAY_TRACING = 	SHADER_FREQUENCY_RAY_GEN | 
									SHADER_FREQUENCY_CLOSEST_HIT | 
									SHADER_FREQUENCY_RAY_MISS | 
									SHADER_FREQUENCY_INTERSECTION | 
									SHADER_FREQUENCY_ANY_HIT,
	SHADER_FREQUENCY_ALL =			SHADER_FREQUENCY_GRAPHICS | 
									SHADER_FREQUENCY_COMPUTE | 	
									SHADER_FREQUENCY_RAY_TRACING,

	SHADER_FREQUENCY_MAX_ENUM = 0x7FFFFFFF, //
};
using ShaderFrequency = uint32_t;

enum AttachmentLoadOp : uint32_t
{
    ATTACHMENT_LOAD_OP_LOAD = 0,
    ATTACHMENT_LOAD_OP_CLEAR,
    ATTACHMENT_LOAD_OP_DONT_CARE,

    ATTACHMENT_LOAD_OP_MAX_ENUM,	//
};

enum AttachmentStoreOp : uint32_t
{
    ATTACHMENT_STORE_OP_STORE = 0,
    ATTACHMENT_STORE_OP_DONT_CARE = 1,

    ATTACHMENT_STORE_OP_MAX_ENUM, 	//
} ;

// 多重采样附件中多重采样值的解析模式
enum class ResolveMode :uint32_t
{
	RESOLVE_MODE_NONE = 0,
	RESOLVE_MODE_SAMPLE_ZERO,
	RESOLVE_MODE_AVERAGE,
	RESOLVE_MODE_MIN,
	RESOLVE_MODE_MAX,

	RESOLVE_MODE_MAX_ENUM,
};

// 将默认行为显式标出，避免设置无效位
enum RenderingFlagBits :uint32_t
{
	RENDERING_CONTENTS_SECONDARY_COMMAND_BUFFERS = 0,
	RENDERING_SUSPENDING = 1 << 0,
	RENDERING_RESUMING = 1 << 1,

	RENDERING_MAX_ENUM = 0x7FFFFFFF,
};
using RenderingFlags = uint32_t;

// 图元类型
enum PrimitiveType : uint32_t
{
	PRIMITIVE_TYPE_TRIANGLE_LIST = 0,
	PRIMITIVE_TYPE_TRIANGLE_STRIP,
	PRIMITIVE_TYPE_LINE_LIST,
	PRIMITIVE_TYPE_POINT_LIST,	

	PRIMITIVE_TYPE_MAX_ENUM,	//
};

// 面填充模式
enum RasterizerFillMode : uint32_t
{
	FILL_MODE_POINT = 0,
	FILL_MODE_WIREFRAME,
	FILL_MODE_SOLID,

    FILL_MODE_MAX_ENUM,  //
};

// 面裁剪模式
enum RasterizerCullMode : uint32_t
{
	CULL_MODE_NONE = 0,
	CULL_MODE_FRONT,     
	CULL_MODE_BACK,

    CULL_MODE_MAX_ENUM,  //
};

// 深度裁剪 OR 深度钳制
enum RasterizerDepthClipMode : uint32_t
{
	DEPTH_CLIP = 0,
	DEPTH_CLAMP,

	DEPTH_CLIP_MODE_MAX_ENUM,    //
};

// 比较方式
enum CompareFunction : uint32_t
{
	COMPARE_FUNCTION_LESS = 0,
	COMPARE_FUNCTION_LESS_EQUAL,
	COMPARE_FUNCTION_GREATER,
	COMPARE_FUNCTION_GREATER_EQUAL,
	COMPARE_FUNCTION_EQUAL,
	COMPARE_FUNCTION_NOT_EQUAL,
	COMPARE_FUNCTION_NEVER,
	COMPARE_FUNCTION_ALWAYS,

	COMPARE_FUNCTION_MAX_ENUM,   //
};

// 采样缩减模式
enum SamplerReductionMode : uint32_t
{
	SAMPLER_REDUCTION_MODE_WEIGHTED_AVERAGE = 0,	// 加权平均
	SAMPLER_REDUCTION_MODE_MIN,						// 取最小
	SAMPLER_REDUCTION_MODE_MAX,						// 取最大

	SAMPLER_REDUCTION_MODE_MAX_ENUM,   //
};

// 模板操作
enum StencilOp : uint32_t
{
	STENCIL_OP_KEEP = 0,				// 保持不变
	STENCIL_OP_ZERO,					// 置零
	STENCIL_OP_REPLACE,					// 替换成新值
	STENCIL_OP_SATURATED_INCREMENT,		// 饱和加1	
	STENCIL_OP_SATURATED_DECREMENT,		// 饱和减1
	STENCIL_OP_INVERT,					// 按位取反
	STENCIL_OP_INCREMENT,				// 加1(可能溢出回绕)
	STENCIL_OP_DECREMENT,				// 减1(可能下溢回绕)

    STENCIL_OP_MAX_ENUM, //
};

enum BlendOp : uint32_t
{
	BLEND_OP_ADD = 0,
	BLEND_OP_SUBTRACT,					// 减
	BLEND_OP_REVERSE_SUBTRACT,			// 反减
    BLEND_OP_MIN,
    BLEND_OP_MAX,

    BLEND_OP_MAX_ENUM, //
};

// 混合因子
enum BlendFactor : uint32_t
{
    BLEND_FACTOR_ZERO = 0,
    BLEND_FACTOR_ONE,
    BLEND_FACTOR_SRC_COLOR,
    BLEND_FACTOR_ONE_MINUS_SRC_COLOR,
    BLEND_FACTOR_DST_COLOR,
    BLEND_FACTOR_ONE_MINUS_DST_COLOR,
    BLEND_FACTOR_SRC_ALPHA,
    BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
    BLEND_FACTOR_DST_ALPHA,
    BLEND_FACTOR_ONE_MINUS_DST_ALPHA,
    BLEND_FACTOR_SRC_ALPHA_SATURATE,
    BLEND_FACTOR_CONSTANT_COLOR,
    BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR,

    BLEND_FACTOR_MAX_ENUM, //
};

enum ColorWriteMaskBits : uint32_t
{
	COLOR_MASK_RED = 1 << 0,
	COLOR_MASK_GREEN = 1 << 1,
	COLOR_MASK_BLUE = 1 << 2,
	COLOR_MASK_ALPHA = 1 << 3,

	COLOR_MASK_NONE  = 0,
	COLOR_MASK_RGB   = COLOR_MASK_RED | COLOR_MASK_GREEN | COLOR_MASK_BLUE,
	COLOR_MASK_RGBA  = COLOR_MASK_RED | COLOR_MASK_GREEN | COLOR_MASK_BLUE | COLOR_MASK_ALPHA,
	COLOR_MASK_RG    = COLOR_MASK_RED | COLOR_MASK_GREEN,
	COLOR_MASK_BA    = COLOR_MASK_BLUE | COLOR_MASK_ALPHA,
};
using ColorWriteMasks = uint32_t;

// 索引间接绘制
struct RHIIndexedIndirectCommand 
{
    uint32_t    indexCount;
    uint32_t    instanceCount;
    uint32_t    firstIndex;
    int32_t     vertexOffset;
    uint32_t    firstInstance;
};

struct RHIIndirectCommand
{
    uint32_t    vertexCount;
    uint32_t    instanceCount;
    uint32_t    firstVertex;
    uint32_t    firstInstance;
};

enum RHIDgcTokenType : uint32_t
{
    RHI_DGC_TOKEN_EXECUTION_SET,     // 流数据=u32执行集下标
    RHI_DGC_TOKEN_PUSH_CONSTANT,     // 流数据=raw数据块（写进pushOffset起的pushSize字节）
    RHI_DGC_TOKEN_INDEX_BUFFER,      // 流数据=addr 8B+size u32+indexType u32（VULKAN模式，官方结构16B）
    RHI_DGC_TOKEN_DRAW,              // 流数据=VkDrawIndirectCommand
    RHI_DGC_TOKEN_DRAW_INDEXED,      // 流数据=VkDrawIndexedIndirectCommand
};

#define RHI_DGC_MAX_TOKEN_COUNT 8

struct RHIDgcToken
{
    RHIDgcTokenType type;
    uint32_t streamOffset;           // 行内字节偏移
    uint32_t pushOffset;             // PUSH_CONSTANT专用：写进push块的偏移
    uint32_t pushSize;               // PUSH_CONSTANT专用：字节数
    ShaderFrequency stageFlags;      // EXECUTION_SET/PUSH_CONSTANT专用：着色器阶段位
};

struct RHIDgcExecutionInfo
{
    RHIGraphicsPipelineRef initialPipeline;   // 创建当事人：文法layout来源+执行集initial+Draw预绑保底 三合一
    uint32_t capacity;                        // 执行集容量=write-once位图位宽
    uint32_t maxSequenceCount;                // 行数上限（preprocess查询口径——三者同源）
    uint32_t maxDrawCount;                    // 每序列draw数（恒1）
    uint32_t streamStride;                    // 行宽字节（64/32）
    RHIDgcToken tokens[RHI_DGC_MAX_TOKEN_COUNT];
    uint32_t tokenCount;
};

struct RHIGeneratedCommandsInfoEXT
{
    RHIBufferRef streamBuffer;           // 行数据（间接命令流；Vulkan内部取BDA）
    uint64_t     streamSize;             // 行数据区大小（indirectAddressSize）
    RHIBufferRef sequenceCountBuffer;    // u32行数载体（GPU产物或CPU常量；Vulkan内部取BDA）
    uint64_t     sequenceCountOffset;    // count在载体内的字节偏移（cluster meta=execCount域；mesh=0）
    RHIDgcExecutionRef resource;         // 段执行器（文法+执行集+上限+汇编尺寸一揽子）
    RHIBufferRef preprocess;             // 汇编产物（本帧槽块；资源每帧槽实例恰一块）
};

enum RHIGeometryFlagBits : uint32_t	// 几何构建flags（BLAS三角几何用；TLAS的instances几何不在不透明度判定链上，恒0）
{
	RHI_GEOMETRY_OPAQUE = 1 << 0,						// opaque：命中不走any-hit确认
	RHI_GEOMETRY_NO_DUPLICATE_ANY_HIT = 1 << 1,

	RHI_GEOMETRY_FLAG_MAX_ENUM = 0x7FFFFFFF,
};

enum RHIAccelerationStructureBuildFlagBits : uint32_t
{
	RHI_BUILD_ALLOW_UPDATE = 1 << 0,					// 开启后才能UPDATE(refit)；UPDATE契约=各构建参数须与上次BUILD一致
	RHI_BUILD_PREFER_FAST_TRACE = 1 << 2,				// 静态几何首选
	RHI_BUILD_PREFER_FAST_BUILD = 1 << 3,

	RHI_BUILD_FLAG_MAX_ENUM = 0x7FFFFFFF,
};

enum RHIGeometryInstanceFlagBits : uint32_t	// 逐instance flags（不透明度覆盖/背面剔除；instance层优先于BLAS几何层）
{
	RHI_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE = 1 << 0,
	RHI_GEOMETRY_INSTANCE_TRIANGLE_FRONT_COUNTERCLOCKWISE = 1 << 1,
	RHI_GEOMETRY_INSTANCE_FORCE_OPAQUE = 1 << 2,		// 覆盖实例内所有几何为opaque
	RHI_GEOMETRY_INSTANCE_FORCE_NO_OPAQUE = 1 << 3,	// 覆盖实例内所有几何为非opaque

	RHI_GEOMETRY_INSTANCE_FLAG_MAX_ENUM = 0x7FFFFFFF,
};

// instance mask位规划（Ray Mask Culling：mask & cullMask == 0则丢弃交点；cullMask由traceRay侧指定）
enum RHIAccelerationStructureInstanceMaskBits : uint32_t
{
	RHI_INSTANCE_MASK_SCENE = 1 << 0,					// bit0=场景/GI可见（默认可见性，存量0xFF射线兼容）
	RHI_INSTANCE_MASK_SHADOW_CASTER = 1 << 1,			// bit1=阴影投射体（材质CastShadow填充，阴影射线专用）

	RHI_INSTANCE_MASK_MAX_ENUM = 0x7FFFFFFF,
};

struct RHIAccelerationStructureInstanceInfo
{
	float    	transform[3][4] = { 0.0f };

    uint32_t    instanceIndex;
    uint32_t    mask = RHI_INSTANCE_MASK_SCENE | RHI_INSTANCE_MASK_SHADOW_CASTER;
    uint32_t    shaderBindingTableOffset;
	uint32_t	flags = RHI_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE;	// RHIGeometryInstanceFlagBits
    RHIBottomLevelAccelerationStructureRef    blas;
    RHIClusterBottomLevelStructureRef    cblas;   
};

// 薄顶盖每帧构建（BUILD_CLUSTERS_BOTTOM_LEVEL，EXPLICIT destinations）——一命令组全部模型。
// infoBuffer=srcInfosArray源（16B/模型{count,stride,u64 refAddress}；count=traversal原子append产物，
// writer线程DFS前自复位——单线程写单模型count，帧槽fence保上帧build读毕，零reset机制）
struct RHIClusterBottomLevelBuildInfoNV
{
    RHIBufferRef infoBuffer;        // srcInfosArray（16B×modelCount，本帧槽）
    RHIBufferRef dstAddressBuffer;  // EXPLICIT目的地（u64×modelCount，加载期烙死，本帧槽）；IMPLICIT=驱动回写目标
    RHIBufferRef dstSizeBuffer;     // 逐模型AS尺寸（u32×modelCount，加载期查询，本帧槽）
    RHIBufferRef scratch;           // 本帧槽scratch（尺寸=加载期按(Σ,max)查询）
    uint32_t modelCount = 0;        // maxAccelerationStructureCount（host）
    uint32_t maxClustersPerAS = 0;  // opInput约束：单AS最大簇引用数
    uint32_t totalClustersMax = 0;  // opInput约束：Σ簇引用上限
    uint32_t useImplicit = 0;       // 1=IMPLICIT_DESTINATIONS（UE恒IMPLICIT+样例默认形态——
                                    //   EXPLICIT下BL不传播clusterID已字节级定罪；IMPLICIT下驱动自选地址+回写dstAddressBuffer）
    RHIBufferRef implicitPoolBuffer;        // IMPLICIT池缓冲（dstImplicitData解析源；与兄弟字段同形态=资源+偏移）
    uint64_t implicitPoolAddressOffset = 0; // 池内偏移（slot/奇偶sub-arena算术由调用方持有）
};

struct Extent2D 
{
    uint32_t    width = 0;
    uint32_t    height = 0;

	friend bool operator==(const Extent2D& a, const Extent2D& b)
	{
		return 	a.width == b.width &&
				a.height == b.height;
	}

	const uint32_t MipSize() const 
	{ 
		return (uint32_t)(std::floor(std::log2(std::max(width, height)))) + 1; 
	}

};

struct Extent3D 
{
    uint32_t    width = 0;
    uint32_t    height = 0;
    uint32_t    depth = 0;

	friend bool operator==(const Extent3D& a, const Extent3D& b)
	{
		return 	a.width == b.width &&
				a.height == b.height &&
				a.depth == b.depth;
	}
	
	const uint32_t MipSize() const 
	{ 
		return (uint32_t)(std::floor(std::log2(std::max(width, std::max(height, depth))))) + 1; 
	}

};

struct Offset2D 
{
    uint32_t    x = 0;
    uint32_t    y = 0;

	friend Offset2D operator+(const Offset2D& a, const Offset2D& b)
	{
		return {
			.x = a.x + b.x,
			.y = a.y + b.y
		};
	}

	friend bool operator==(const Offset2D& a, const Offset2D& b)
	{
		return 	a.x == b.x &&
				a.y == b.y;
	}

};

struct Offset3D 
{
    uint32_t    x = 0;
    uint32_t    y = 0;
    uint32_t    z = 0;

	friend Offset3D operator+(const Offset3D& a, const Offset3D& b)
	{
		return {
			.x = a.x + b.x,
			.y = a.y + b.y,
			.z = a.z + b.z
		};
	}

	friend bool operator==(const Offset3D& a, const Offset3D& b)
	{
		return 	a.x == b.x &&
				a.y == b.y &&
				a.z == b.z;
	}

};

struct Rect2D 
{
    Offset2D    offset = {};
    Extent2D    extent = {};
};

struct Color3 
{
    float r = 0.0f;
	float g = 0.0f;
	float b = 0.0f;
};

struct Color4 
{
    float r = 0.0f;
	float g = 0.0f;
	float b = 0.0f;
	float a = 0.0f;
};

struct TextureSubresourceRange 
{
	TextureAspectFlags	  aspect = TEXTURE_ASPECT_NONE;
    uint32_t              baseMipLevel = 0;
    uint32_t              levelCount = 0;
    uint32_t              baseArrayLayer = 0;
    uint32_t              layerCount = 0;

	uint32_t			  __padding = 0;	

	friend bool operator==(const TextureSubresourceRange& a, const TextureSubresourceRange& b)
	{
		return 	a.aspect == b.aspect &&
				a.baseMipLevel == b.baseMipLevel &&
				a.levelCount == b.levelCount &&
				a.baseArrayLayer == b.baseArrayLayer &&
				a.layerCount == b.layerCount;
	}

	bool IsDefault() 
	{
		return 	aspect == TEXTURE_ASPECT_NONE &&
				baseMipLevel == 0 &&
				levelCount == 0 &&
				baseArrayLayer == 0 &&
				layerCount == 0;
	}

};

struct TextureSubresourceLayers
{
	TextureAspectFlags	  aspect = TEXTURE_ASPECT_NONE;
    uint32_t              mipLevel = 0;
    uint32_t              baseArrayLayer = 0;
    uint32_t              layerCount = 0;

	friend bool operator==(const TextureSubresourceLayers& a, const TextureSubresourceLayers& b)
	{
		return 	a.aspect == b.aspect &&
				a.mipLevel == b.mipLevel &&
				a.baseArrayLayer == b.baseArrayLayer &&
				a.layerCount == b.layerCount;
	}

	bool IsDefault() 
	{
		return 	aspect == TEXTURE_ASPECT_NONE &&
				mipLevel == 0 &&
				baseArrayLayer == 0 &&
				layerCount == 0;
	}

};

struct ClearAttachment
{
	uint32_t binding = 0;
	TextureAspectFlags aspect = TEXTURE_ASPECT_NONE;
	Color4 clearColor = {};
};

// 所在队列族的信息
struct RHIQueueInfo
{
	QueueType type;		// 队列类型
	uint32_t index;		// 所在队列族的索引
};

struct RHISwapchainInfo
{
	RHISurfaceRef surface;
	RHIQueueRef presentQueue;

	uint32_t imageCount;
	Extent2D extent;
	RHIFormat format;

};

struct RHICommandPoolInfo
{
	RHIQueueRef queue;

};

struct RHIBufferInfo
{
	uint64_t size;

	MemoryUsage memoryUsage = MEMORY_USAGE_GPU_ONLY;
	ResourceType type = RESOURCE_TYPE_BUFFER;

	ResourceSharingMode sharingMode = RESOURCE_SHARING_TYPE_EXCLUSIVE;

	std::array<uint32_t, QUEUE_TYPE_MAX_ENUM> concurrentFamilies = {};
	uint32_t concurrentFamilyCount = 0;

	BufferCreationFlags creationFlag = BUFFER_CREATION_NONE;

};

struct RHITextureInfo
{
	RHIFormat format;
	Extent3D extent;
	uint32_t arrayLayers = 1;
	uint32_t mipLevels = 1;

	MemoryUsage memoryUsage = MEMORY_USAGE_GPU_ONLY;
	ResourceType type = RESOURCE_TYPE_TEXTURE;

	ResourceSharingMode sharingMode = RESOURCE_SHARING_TYPE_EXCLUSIVE;

	std::array<uint32_t, QUEUE_TYPE_MAX_ENUM> concurrentFamilies = {};
	uint32_t concurrentFamilyCount = 0;

	TextureCreationFlags creationFlag = TEXTURE_CREATION_NONE;

	inline uint64_t get_size() const
	{
		uint64_t bytesPerPixel = RHIFormatBytesPerPixel(format);
		uint64_t baseSize = static_cast<uint64_t>(extent.width)
			* extent.height
			* std::max(extent.depth, 1u)
			* bytesPerPixel;
		if (mipLevels <= 1) return baseSize;
		return baseSize + baseSize / 3;
	}


	friend bool operator== (const RHITextureInfo& a, const RHITextureInfo& b)
	{
		return  a.format == b.format &&
				a.extent == b.extent &&
				a.arrayLayers == b.arrayLayers &&
				a.mipLevels == b.mipLevels &&
				a.memoryUsage == b.memoryUsage &&
				a.type == b.type &&
				a.sharingMode == b.sharingMode &&
				a.concurrentFamilyCount == b.concurrentFamilyCount &&
				a.concurrentFamilies == b.concurrentFamilies &&
				a.creationFlag == b.creationFlag;
	}

};

struct RHITextureViewInfo 
{
    RHITextureRef texture;
    RHIFormat format = FORMAT_UKNOWN;			// 此时取texture的format
	TextureViewType viewType = VIEW_TYPE_2D;

    TextureSubresourceRange subresource = {};	// 此时取texture的默认range

	friend bool operator== (const RHITextureViewInfo& a, const RHITextureViewInfo& b)
	{
		return  a.texture.get() == b.texture.get() &&
				a.format == b.format &&
				a.viewType == b.viewType &&
				a.subresource == b.subresource;
	}

};

struct RHISamplerInfo 
{
	FilterType minFilter = FILTER_TYPE_LINEAR;
    FilterType magFilter = FILTER_TYPE_LINEAR;
    MipMapMode mipmapMode = MIPMAP_MODE_LINEAR;
    AddressMode addressModeU = ADDRESS_MODE_REPEAT;
    AddressMode addressModeV = ADDRESS_MODE_REPEAT;
    AddressMode addressModeW = ADDRESS_MODE_REPEAT;
    CompareFunction compareFunction = COMPARE_FUNCTION_NEVER;
	SamplerReductionMode reductionMode = SAMPLER_REDUCTION_MODE_WEIGHTED_AVERAGE;

	float mipLodBias = 0.0f;			// Mip层的偏移，正值会让纹理更模糊，负值更锐利
	float maxAnisotropy = 0.0f;			// (Anisotroy = "各向异性过滤")

};

struct RHIShaderInfo
{
	std::string entry = "main";

	ShaderFrequency frequency;
	std::vector<uint8_t> code;
	std::string debugName;    
};

// 着色器绑定表
struct RHIShaderBindingTableInfo
{
	void AddRayGenGroup(RHIShaderRef rayGenShader) { rayGenGroups.push_back(rayGenShader); }
	void AddHitGroup(	RHIShaderRef closestHitShader,
						RHIShaderRef anyHitShader,
						RHIShaderRef intersectionShader) 
	{ 
		hitGroups.push_back({closestHitShader, anyHitShader, intersectionShader}); 
	}
	void AddMissGroup(RHIShaderRef rayMissShader) { missGroups.push_back(rayMissShader); }

	// v2SBT hit区record扩张——record=句柄+payload两段
	// hitRecordCount：record铺设数（0=hitGroups.size()，存量行为不变；>组数→铺到N条，record i装第(i%组数)组句柄）
	// hitRecordPayloadSize：每record句柄后的payload字节数（0=纯句柄；stride=roundUp(句柄+payload, shaderGroupHandleSize)）
	// 铺的是SBT buffer记录（句柄字节复制/payload区0xFF填充），pipeline组数恒=hitGroups.size()（4096组驱动挂死教训）
	uint32_t hitRecordCount     = 0;
	uint32_t hitRecordPayloadSize = 0;

	struct HitGroup
	{
		RHIShaderRef closestHitShader;			// 最近命中着色器
		RHIShaderRef anyHitShader;				// 任意命中着色器
		RHIShaderRef intersectionShader;		// 相交着色器
	};

	std::vector<RHIShaderRef> rayGenGroups;		// 光线生成的入口点,决定光线的 from 和 to
	std::vector<HitGroup> hitGroups;
	std::vector<RHIShaderRef> missGroups;

};

// TLAS创建信息（纯创建期契约：flags创建期烧死，帧内构建不接收flags）
struct RHITopLevelAccelerationStructureInfo
{
	uint32_t maxInstance;		// 超额容量（尺寸查询按此分配；帧内构建instance数须≤此值）
	uint32_t flags = RHI_BUILD_PREFER_FAST_BUILD;	
};

// BLAS几何切片：共享单buffer对上的一个IB窗口=一个geometry（UE FStaticMeshSection/segment语义，非物理拆分）
struct RHIBlasGeometrySlice
{
	uint32_t triangleNum = 0;       // 本段三角形数
	uint32_t indexOffset = 0;       // 本段在IB内的起始偏移（字节单位，直通buildRange.primitiveOffset）
};

struct RHIBottomLevelAccelerationStructureInfo
{
	RHIBufferRef vertexBuffer;
	RHIBufferRef indexBuffer;
	uint32_t vertexStride = 0;
	uint32_t vertexOffset = 0;
	uint32_t vertexCount = 0;    // BLAS几何真实顶点数
	uint32_t geometryFlags = RHI_GEOMETRY_OPAQUE;			// RHIGeometryFlagBits（alpha-test材质去OPAQUE）
	uint32_t buildFlags = RHI_BUILD_PREFER_FAST_TRACE;		// RHIAccelerationStructureBuildFlagBits
	std::vector<RHIBlasGeometrySlice> geometrySlices;		// 每切片一geometry窗口

};

// 刀3 CLAS（VK_NV_cluster_acceleration_structure）：单簇构建描述（BuildClusterAccelerationStructuresNV入参）。
// 页直引：偏移=sourceBuffer内绝对字节偏移（全局页字节基址+页段基址+簇内偏移×步长，manager侧换算），
// 几何零物化——build命令直接从页buffer读位置(u16索引/f32位置)组AS
struct RHIClusterBuildDescNV
{
	uint64_t vertexByteOffset = 0;      // 位置段（f32×3连续，stride=12）
	uint64_t indexByteOffset = 0;       // 索引段（u16连续，stride=2；前缀=真实三角域）
	uint32_t triangleCount = 0;         // 真实三角数（ghost凑位不进build）
	uint32_t vertexCount = 0;
	uint32_t clusterID = 0;             // 命中侧OpRayQueryGetIntersectionClusterIdNV原样返回：{page:16,clusterInPage:16}全局打包
	uint32_t geometryIndexBase = 0;     // per-triangle geometryIndex基值（geometryIndexAndFlagsBuffer逐三角packed；默认0=全零packed。
	                                    //   A′定位刀验证通道后退役，留作per-簇身份API位——VULKANRHI侧VUID-10496对账在）
	uint32_t positionTruncateBitCount = 0;   // 位置量化位数控（0=页f32全精度，生产恒0；样例vk_lod_clusters恒非0）
};

// clasp建造输入——一次NV批量build（EXPLICIT destinations）的全部原料。
// 建造一体构造（加载期一次，immediate submit——经典BLAS同款收尾）；产物=池buffer+逐簇地址
struct RHIClusterAccelerationStructureInfoNV
{
	RHIBufferRef vertexSourceBuffer;	// 位置源（全局页buffer直引）
	RHIBufferRef indexSourceBuffer;		// u32索引暂存（调用方装配物化；资源保活镜像——build直引其内存）
	std::vector<RHIClusterBuildDescNV> descs;	// 逐簇建造描述（调用方从页数据装配）
};

// cblas户口输入——既有buffer区间上的AS对象注册（只办户口不build，VUID-12281合规；
// 原CreateBottomLevelAccelerationStructureObject功能收编）。槽语义（FRAMES_IN_FLIGHT/奇偶半区）
// 由调用方换算成全池绝对offset传入——本结构不知道槽的存在
struct RHIClusterBottomLevelStructureInfo
{
	RHIBufferRef arenaBuffer;	// 合并池宿主（资源持引用保活——carve所在buffer不得悬空）
	uint64_t offset = 0;		// 全池绝对字节偏移（含槽基）
	uint64_t size = 0;			// carve字节数（host尺寸查询对齐256后）
};

// 着色器资源绑定条目
struct ShaderResourceEntry 
{
	// std::string name;

    uint32_t set = 0;
    uint32_t binding = 0;
	uint32_t size = 1;			// 数组大小
	ShaderFrequency frequency = SHADER_FREQUENCY_ALL;

	ResourceType type = RESOURCE_TYPE_NONE;
	bool used = true;			// 反射填充：该绑定是否被shader静态使用（声明未使用的不需要后备，校验器跳过）
    // TextureViewType textureViewType = VIEW_TYPE_UNDEFINED;	// 只有反射会填的信息，创建描述符绑定并不需要

	friend bool operator== (const ShaderResourceEntry& a, const ShaderResourceEntry& b)
	{
		return  a.set == b.set &&
				a.binding == b.binding &&
				a.size == b.size &&
				a.frequency == b.frequency &&
				a.type == b.type;
				// a.textureViewType == b.textureViewType;
	}

};

struct ShaderReflectInfo
{
    std::string name;

    ShaderFrequency frequency;
    std::vector<ShaderResourceEntry> resources;
	bool usePushConstant = false;		// shader是否声明了push constant block
	uint32_t pushConstantSize = 0;		// 使用的最大block大小
	std::unordered_set<std::string> definedSymbols;
	std::array<RHIFormat, MAX_SHADER_IN_OUT_VARIABLES> inputVariables = {};		// 按照location做索引
	std::array<RHIFormat, MAX_SHADER_IN_OUT_VARIABLES> outputVariables = {};
    uint32_t localSizeX = 0;
    uint32_t localSizeY = 0;
    uint32_t localSizeZ = 0;

	bool DefinedSymbol(std::string symbol) const { return definedSymbols.find(symbol) != definedSymbols.end(); }

};

struct PushConstantInfo
{
	uint32_t size = 128;
	ShaderFrequency frequency;
};

// Attachment = 声明的渲染目标
// Sampler = 绑定的纹理资源

struct AttachmentInfo
{
	// 附件绑定的纹理视图,即我们渲染目标本身
	RHITextureViewRef	textureView		= nullptr;	
	// 该附件当前所处的资源状态
	RHIResourceState	currentState = RESOURCE_STATE_UNDEFINED;

	// 解析模式，非RESOLVE_MODE_NONE表示将 MSAA 附件解析到 resolveTextureView
	ResolveMode			resolveMode = ResolveMode::RESOLVE_MODE_NONE;
	// 单采样的解析目标纹理视图
	RHITextureViewRef	resolveTextureView = nullptr;
	// 解析目标当前的资源状态，用于布局转换
	RHIResourceState	resolveCurrentState = RESOURCE_STATE_UNDEFINED;

	AttachmentLoadOp 	loadOp          = ATTACHMENT_LOAD_OP_DONT_CARE;
	AttachmentStoreOp	storeOp			= ATTACHMENT_STORE_OP_DONT_CARE;

	Color4				clearColor		= {0.0f, 0.0f, 0.0f, 0.0f};
	float				clearDepth 		= 1.0f;
	uint32_t			clearStencil 	= 0;
};

struct RHIRenderingInfo
{
	std::array<AttachmentInfo, MAX_RENDER_TARGETS> colorAttachments = {};
	//AttachmentInfo depthAttachment = {};
	//AttachmentInfo stencilAttachment = {};
	AttachmentInfo depthStencilAttachment = {};

	Extent2D extent = {};
	Offset2D offset = {};
	uint32_t layers = 1;

	RenderingFlags renderingFlags = 0;

	uint32_t multiviewCount = 0;
};

// 静态采样器（声明即绑定）：RS声明表携带采样器值，set创建/池化领用时自动播种进对应binding——
// 内容帧间不变，引擎侧无须逐pass喂采样器（原pass->samplers旁路已删）。与entries分列：
// entries是纯布局（池键/边校验/反射匹配），本表是"布局+值"
struct RHIStaticSampler
{
    uint32_t set = 0;
    uint32_t binding = 0;
    uint32_t index = 0;             // 数组元素（离散采样器恒0）
    RHISamplerRef sampler = nullptr;
};

struct RHIRootSignatureInfo	
{
	// Sakura中使用了shader反射来获取全部的绑定资源信息，在函数CGPUUtil_InitRSParamTables中，
	// 因此初始化创建时只传了着色器而没有绑定的信息
	// 拆分一下把手动创建补上

	RHIRootSignatureInfo& AddPushConstant(const PushConstantInfo& pushConstant) { pushConstants.push_back(pushConstant); return *this; }
	RHIRootSignatureInfo& AddStaticSampler(const RHIStaticSampler& staticSampler) { staticSamplers.push_back(staticSampler); return *this; }
	RHIRootSignatureInfo& AddEntry(const ShaderResourceEntry& entry);
	RHIRootSignatureInfo& AddEntry(const RHIRootSignatureInfo& other);
	RHIRootSignatureInfo& AddEntryFromReflect(RHIShaderRef shader);
	const std::vector<PushConstantInfo>& GetPushConstants() const { return pushConstants; }
	const std::vector<ShaderResourceEntry>& GetEntries() const { return entries; }
	const std::vector<RHIStaticSampler>& GetStaticSamplers() const { return staticSamplers; }

protected:
	std::vector<ShaderResourceEntry> entries;
	std::vector<RHIStaticSampler> staticSamplers;
	std::vector<PushConstantInfo> pushConstants;
	
};

struct RHIDescriptorUpdateInfo
{
	uint32_t binding = 0;
	uint32_t index = 0;

	ResourceType resourceType = RESOURCE_TYPE_NONE;		// 指明哪个成员有效

	RHIBufferRef buffer;
	RHITextureViewRef textureView;
	RHISamplerRef sampler;
	RHITopLevelAccelerationStructureRef tlas;

	RHIResourceState state = RESOURCE_STATE_UNDEFINED;	// 绑定时该资源的屏障状态（如RDG边的访问状态）：
														// 提供→按状态推导布局（与附件侧ResourceStateToImageLayout同源，
														// 声明与屏障单一真值）；缺省→按resourceType回退（per-frame等静态绑定路径）

	uint64_t bufferOffset = 0;	// 仅buffer使用
	uint64_t bufferRange = 0;

};

struct RHIRasterizerStateInfo
{
	RasterizerFillMode fillMode = FILL_MODE_SOLID;
	RasterizerCullMode cullMode = CULL_MODE_BACK;
    RasterizerDepthClipMode depthClipMode = DEPTH_CLIP;

	float depthBias = 0.0f;
	float slopeScaleDepthBias = 0.0f;

	friend bool operator== (const RHIRasterizerStateInfo& a, const RHIRasterizerStateInfo& b)
	{
		return 	a.fillMode 				== b.fillMode &&
				a.cullMode 				== b.cullMode &&
				a.depthClipMode 		== b.depthClipMode &&
				a.depthBias 			== b.depthBias &&
				a.slopeScaleDepthBias 	== b.slopeScaleDepthBias;
	};

};

struct RHIDepthStencilStateInfo
{
	CompareFunction depthTest = COMPARE_FUNCTION_LESS_EQUAL;
	bool enableDepthTest = true;
	bool enableDepthWrite = true;

	bool __padding[2] = { 0 };

	// bool enableFrontFaceStencil = false;
	// CompareFunction frontFaceStencilTest = COMPARE_FUNCTION_ALWAYS;
	// StencilOp frontFaceStencilFailStencilOp = STENCIL_OP_KEEP;
	// StencilOp frontFaceDepthFailStencilOp = STENCIL_OP_KEEP;
	// StencilOp frontFacePassStencilOp = STENCIL_OP_KEEP;

	// bool enableBackFaceStencil = false;
	// CompareFunction backFaceStencilTest = COMPARE_FUNCTION_ALWAYS;
	// StencilOp backFaceStencilFailStencilOp = STENCIL_OP_KEEP;
	// StencilOp backFaceDepthFailStencilOp = STENCIL_OP_KEEP;
	// StencilOp backFacePassStencilOp = STENCIL_OP_KEEP;

	// uint8_t stencilReadMask = 0xFF;
	// uint8_t stencilWriteMask = 0xFF;
	
	friend bool operator== (const RHIDepthStencilStateInfo& a, const RHIDepthStencilStateInfo& b)
	{	
		return 	a.depthTest == b.depthTest &&
				a.enableDepthTest == b.enableDepthTest &&
				a.enableDepthWrite == b.enableDepthWrite;
				// a.enableFrontFaceStencil 		== b.enableFrontFaceStencil &&
				// a.frontFaceStencilTest 			== b.frontFaceStencilTest &&
				// a.frontFaceStencilFailStencilOp == b.frontFaceStencilFailStencilOp &&
				// a.frontFaceDepthFailStencilOp 	== b.frontFaceDepthFailStencilOp &&
				// a.frontFacePassStencilOp 		== b.frontFacePassStencilOp &&
				// a.enableBackFaceStencil 		== b.enableBackFaceStencil &&
				// a.backFaceStencilTest 			== b.backFaceStencilTest &&
				// a.backFaceStencilFailStencilOp 	== b.backFaceStencilFailStencilOp &&
				// a.backFaceDepthFailStencilOp 	== b.backFaceDepthFailStencilOp &&
				// a.backFacePassStencilOp 		== b.backFacePassStencilOp &&
				// a.stencilReadMask 				== b.stencilReadMask &&
				// a.stencilWriteMask 				== b.stencilWriteMask;
	}

};

struct RHIBlendStateInfo
{
	struct RenderTarget
	{
		BlendOp colorBlendOp = BLEND_OP_ADD;
		BlendFactor colorSrcBlend = BLEND_FACTOR_ONE;
		BlendFactor colorDstBlend = BLEND_FACTOR_ZERO;

		BlendOp alphaBlendOp = BLEND_OP_ADD;
		BlendFactor alphaSrcBlend = BLEND_FACTOR_ONE;
		BlendFactor alphaDstBlend = BLEND_FACTOR_ZERO;

		ColorWriteMasks colorWriteMask = COLOR_MASK_RGBA;

		bool enable = false;

		bool __padding[3] = { 0 };

		friend bool operator== (const RenderTarget& a, const RenderTarget& b)
		{
			return  a.colorBlendOp 		== b.colorBlendOp &&
					a.colorSrcBlend 	== b.colorSrcBlend &&
					a.colorDstBlend 	== b.colorDstBlend &&				
					a.alphaBlendOp 		== b.alphaBlendOp &&
					a.alphaSrcBlend 	== b.alphaSrcBlend &&
					a.alphaDstBlend 	== b.alphaDstBlend &&
					a.colorWriteMask 	== b.colorWriteMask &&
					a.enable 			== b.enable;
		}
	};

	std::array<RenderTarget, MAX_RENDER_TARGETS> renderTargets;
	
	friend bool operator== (const RHIBlendStateInfo& a, const RHIBlendStateInfo& b)
	{
		return a.renderTargets == b.renderTargets;
	}

};

struct VertexElement
{
	uint32_t streamIndex = 0;
	uint32_t attributeIndex = 0;
	RHIFormat format = FORMAT_UKNOWN;
	uint32_t offset = 0;
	uint32_t stride = 0;
	bool useInstanceIndex = false;

	bool __padding[3] = { 0 };

	friend bool operator== (const VertexElement& a, const VertexElement& b) 
	{
		return  a.streamIndex		    == b.streamIndex &&
				a.attributeIndex	    == b.attributeIndex &&		
				a.format			    == b.format &&
				a.offset			    == b.offset &&
				a.stride			    == b.stride &&
				a.useInstanceIndex    	== b.useInstanceIndex;
	}

};

struct VertexInputStateInfo
{
	std::vector<VertexElement> vertexElements;

	friend bool operator== (const VertexInputStateInfo& a, const VertexInputStateInfo& b)
	{
		if(a.vertexElements.size() != b.vertexElements.size()) return false;
		return a.vertexElements == b.vertexElements;
	}
};

//struct AttachmentFormatsInfo
//{
//	std::array<RHIFormat, MAX_RENDER_TARGETS> colorAttachmentFormats = { FORMAT_UKNOWN };
//	RHIFormat					depthStencilAttachmentFormat = FORMAT_UKNOWN;
//
//	friend bool operator==(const AttachmentFormatsInfo& a, const AttachmentFormatsInfo& b)
//	{
//		return a.colorAttachmentFormats == b.colorAttachmentFormats &&
//			a.depthStencilAttachmentFormat == b.depthStencilAttachmentFormat;
//	}
//};

struct RHIGraphicsPipelineInfo
{
	RHIShaderRef					vertexShader;
	RHIShaderRef					geometryShader;
	RHIShaderRef	 				fragmentShader;

	RHIRootSignatureRef				rootSignature;

	VertexInputStateInfo            vertexInputState = {};
	PrimitiveType					primitiveType = PRIMITIVE_TYPE_TRIANGLE_LIST;
	RHIRasterizerStateInfo			rasterizerState = {};
	RHIBlendStateInfo				blendState = {};
	RHIDepthStencilStateInfo		depthStencilState = {};

	// 这个就是所需的附件格式信息
	std::array<RHIFormat, MAX_RENDER_TARGETS> colorAttachmentFormats = { FORMAT_UKNOWN };
	RHIFormat						depthStencilAttachmentFormat = FORMAT_UKNOWN;

	uint32_t viewMask 				= 0b00000000;	// multiview

	// uint32_t						numSamples = 1;		// TODO

	friend bool operator== (const RHIGraphicsPipelineInfo& a, const RHIGraphicsPipelineInfo& b)
	{
		return  a.vertexShader.get() == b.vertexShader.get() &&
				a.geometryShader.get() == b.geometryShader.get() &&
				a.fragmentShader.get() == b.fragmentShader.get() &&
				a.rootSignature.get() == b.rootSignature.get() &&
				a.vertexInputState == b.vertexInputState &&
				a.primitiveType == b.primitiveType &&
				a.rasterizerState == b.rasterizerState &&
				a.blendState == b.blendState &&
				a.depthStencilState == b.depthStencilState &&
				a.colorAttachmentFormats == b.colorAttachmentFormats &&              
				a.depthStencilAttachmentFormat == b.depthStencilAttachmentFormat &&   
				a.viewMask == b.viewMask;
	}

};

struct RHIComputePipelineInfo
{
	RHIShaderRef 					computeShader;

	RHIRootSignatureRef				rootSignature;

	friend bool operator== (const RHIComputePipelineInfo& a, const RHIComputePipelineInfo& b)
	{
		return  a.computeShader.get() == b.computeShader.get() &&
				a.rootSignature.get() == b.rootSignature.get();
	}

};

struct RHIRayTracingPipelineInfo
{
	RHIShaderBindingTableRef 		shaderBindingTable;

	RHIRootSignatureRef				rootSignature;

	friend bool operator== (const RHIRayTracingPipelineInfo& a, const RHIRayTracingPipelineInfo& b)
	{
		return  a.shaderBindingTable.get() == b.shaderBindingTable.get() &&
				a.rootSignature.get() == b.rootSignature.get();
	}

};

struct RHIBufferBarrier
{
    RHIBufferRef buffer;
    RHIResourceState srcState;
    RHIResourceState dstState;

	uint32_t offset = 0;
	uint32_t size = 0;

	// 队列族所有权转移（release/acquire对）
	uint32_t srcQueueFamily = RHI_QUEUE_FAMILY_IGNORED;
	uint32_t dstQueueFamily = RHI_QUEUE_FAMILY_IGNORED;

	// 着色器频率（细化屏障管线阶段用）：src/dst分别为屏障两侧使用该资源的shader频率
	// 默认ALL=旧路径行为（按access宽展开），RDG反射边会填入精确频率
	uint32_t srcFrequency = SHADER_FREQUENCY_ALL;
	uint32_t dstFrequency = SHADER_FREQUENCY_ALL;
};

struct RHITextureBarrier
{
	RHITextureRef texture;
    RHIResourceState srcState;
    RHIResourceState dstState;

	TextureSubresourceRange subresource = {};	// 此时取texture的默认range

	// 队列族所有权转移（release/acquire对）
	uint32_t srcQueueFamily = RHI_QUEUE_FAMILY_IGNORED;
	uint32_t dstQueueFamily = RHI_QUEUE_FAMILY_IGNORED;

	// 着色器频率（细化屏障管线阶段用）：src/dst分别为屏障两侧使用该资源的shader频率
	// 默认ALL=旧路径行为（按access宽展开），RDG反射边会填入精确频率
	uint32_t srcFrequency = SHADER_FREQUENCY_ALL;
	uint32_t dstFrequency = SHADER_FREQUENCY_ALL;
};

//多队列提交 ////////////////////////////////////////////////////////////////////////////////////////////////////////
// 信号量signal项
struct RHISemaphoreSubmitInfo
{
	RHISemaphoreRef semaphore = nullptr;
	uint64_t value = 0;					
	bool isTimeline = false;
};

// 信号量wait项：waitState映射为该wait的pipeline stage mask（后端按等待队列族能力裁剪）
struct RHISemaphoreWaitInfo
{
	RHISemaphoreRef semaphore = nullptr;
	uint64_t value = 0;
	bool isTimeline = false;
	RHIResourceState waitState = RESOURCE_STATE_UNDEFINED;

	// wait窄化：贡献者(RHIResourceState,frequency)对——RDG折叠期累积（RDG层不持Vk类型，
	// 与RHITextureBarrier的state+src/dstFrequency同族模式）；后端逐对展开stage取并。同state下
	// frequency按位OR合并（stage推导对frequency线性，合并精确非保守）。空=该wait含未知贡献者
	// （悬空registry种子/swapchain acquire/join中继）→走waitState宽展开旧路径
	struct WaitUsage { RHIResourceState state; uint32_t frequency; };
	std::vector<WaitUsage> waitUsages;
};

// 单个提交批次（唯一提交单元，三种运行模式统于此）：commandLists的归属队列族须与queue一致
// （RHICommandList::Submit内断言）；数组序=执行序（一次提交内多个primary buffer按序执行，语义等价单buffer串接）。
// commandLists可为空——空提交合法（纯信号量中继/帧尾合批）。
// 每命令流独立pool是VkCommandPool外部同步隔离的刻意选择（并行录制安全），
struct RHIQueueSubmitBatch
{
	RHIQueueRef queue = nullptr;
	std::vector<RHICommandListRef> commandLists;

	std::vector<RHISemaphoreWaitInfo> waits;		// 首条命令前等待
	std::vector<RHISemaphoreSubmitInfo> signals;	// 末条命令后发信

	RHIFenceRef signalFence = nullptr;			// 可选：批完成时signal（CPU侧帧同步）
};

struct RHIQueueSubmitPlan
{
	std::vector<RHIQueueSubmitBatch> batches;	// 数组序=提交序
};
