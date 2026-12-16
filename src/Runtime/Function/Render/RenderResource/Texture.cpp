#include "Texture.h"
#include "Core/Log/log.h"
#include "Core/Util/TimeScope.h"
#include "Function/Global/EngineContext.h"
#include "Function/Render/RHI/RHIStructs.h"
#include "Function/Render/RenderResource/RenderResourceManager.h"
#include <cstdint>
#include <cstring>
#include <string>

#include <stb/stb_image.h>
#include <vector>

BindlessSlot TextureTypeToBindlessSlot(TextureType type)
{
    BindlessSlot slot;
    switch (type) {
    case TEXTURE_TYPE_2D:           slot = BINDLESS_SLOT_TEXTURE_2D;        break;
    case TEXTURE_TYPE_2D_ARRAY:     slot = BINDLESS_SLOT_TEXTURE_2D_ARRAY;  break;
    case TEXTURE_TYPE_CUBE:         slot = BINDLESS_SLOT_TEXTURE_CUBE;      break;
    case TEXTURE_TYPE_3D:           slot = BINDLESS_SLOT_TEXTURE_3D;        break;
    default:                        LOG_FATAL("Unsupported texture type!"); }

    return slot;
}

TextureViewType TextureTypeToViewType(TextureType type)
{
    TextureViewType viewType;
    switch (type) {
    case TEXTURE_TYPE_2D:           viewType = VIEW_TYPE_2D;        break;
    case TEXTURE_TYPE_2D_ARRAY:     viewType = VIEW_TYPE_2D_ARRAY;  break;
    case TEXTURE_TYPE_CUBE:         viewType = VIEW_TYPE_CUBE;      break;
    case TEXTURE_TYPE_3D:           viewType = VIEW_TYPE_3D;        break;
    default:                        LOG_FATAL("Unsupported texture type!"); }    

    return viewType;
}

Texture::Texture(const std::string& path, RHIFormat format)
: textureType(TEXTURE_TYPE_2D)  // 默认
, format(format)
, arrayLayer(1)
{
    this->paths.push_back(path);
    LoadFromFile();
}

Texture::Texture(const std::vector<std::string>& paths, TextureType type)
: textureType(type)             // 默认
, format(FORMAT_R8G8B8A8_SRGB)  
, arrayLayer(paths.size())
{
    this->paths = paths;
    LoadFromFile();
}

Texture::Texture(TextureType type, RHIFormat format, Extent3D extent, uint32_t arrayLayer, uint32_t mipLevels,
                 std::initializer_list<QueueType> concurrentFamilies)
: textureType(type)
, format(format)
, extent(extent)
, arrayLayer(arrayLayer)
{
    for (QueueType t : concurrentFamilies)
        if (this->concurrentFamilyCount < QUEUE_TYPE_MAX_ENUM)
            this->concurrentFamilies[this->concurrentFamilyCount++] = static_cast<uint32_t>(t);
    this->mipLevels = mipLevels == 0 ?
                        extent.MipSize() :
                        mipLevels;
    InitRHI(); 
}

Texture::~Texture()
{
    if(!EngineContext::Destroyed() && textureID != 0) EngineContext::RenderResource()->ReleaseBindlessID(textureID, TextureTypeToBindlessSlot(textureType));
}

// 创建空纹理
void Texture::InitRHI()
{
    ResourceType resourceType = (textureType == TEXTURE_TYPE_CUBE) ? (RESOURCE_TYPE_TEXTURE_CUBE | RESOURCE_TYPE_TEXTURE) : RESOURCE_TYPE_TEXTURE;
    if (IsRWFormat(format))      resourceType |= (RESOURCE_TYPE_RW_TEXTURE | RESOURCE_TYPE_RENDER_TARGET);       // TODO由外部设置做选择会不会更好？

    TextureAspectFlags aspects =    IsDepthStencilFormat(format) ? TEXTURE_ASPECT_DEPTH_STENCIL :
                                    IsDepthFormat(format) ? TEXTURE_ASPECT_DEPTH :
                                    IsStencilFormat(format) ? TEXTURE_ASPECT_STENCIL : TEXTURE_ASPECT_COLOR;

    bool force2D = extent.width == 1 && extent.height == 1; // 1x1 纹理强制 2D，避免 Vulkan 对 1D image 的兼容问题

    RHITextureInfo textureInfo = {
        .format = format,
        .extent = extent,
        .arrayLayers = arrayLayer,
        .mipLevels = mipLevels,
        .memoryUsage = MEMORY_USAGE_GPU_ONLY,
        .type = resourceType,
        .sharingMode = concurrentFamilyCount > 0 ? RESOURCE_SHARING_TYPE_CONCURRENT : RESOURCE_SHARING_TYPE_EXCLUSIVE,
        .concurrentFamilies = concurrentFamilies,
        .concurrentFamilyCount = concurrentFamilyCount,
        .creationFlag = force2D ? TEXTURE_CREATION_FORCE_2D : TEXTURE_CREATION_NONE};
    texture = EngineContext::RHI()->CreateTexture(textureInfo);

    RHITextureViewInfo textureViewInfo = {
        .texture = texture,
        .format = format,
        .viewType = TextureTypeToViewType(textureType),
        .subresource = { aspects, 0, mipLevels, 0, arrayLayer}};
    textureView = EngineContext::RHI()->CreateTextureView(textureViewInfo);

    // EngineContext::RHI()->GetImmediateCommand()->TextureBarrier({texture, RESOURCE_STATE_UNDEFINED, RESOURCE_STATE_SHADER_RESOURCE});
}

// 从磁盘加载图片
void Texture::LoadFromFile()
{
    if(textureType == TEXTURE_TYPE_CUBE && arrayLayer != 6)
    {
        LOG_DEBUG("Wrong file num with texture type cube!"); 
        return;        
    }
    if(textureType == TEXTURE_TYPE_3D)
    {
        LOG_DEBUG("3D texture file is not supported for now!"); 
        return;        
    }

    bool initRHI = false;
    for (uint32_t i = 0; i < arrayLayer; i++)
    {
        std::vector<uint8_t> data;
        EngineContext::File()->LoadBinary(paths[i], data);

        int targetChannel = FormatChanelCounts(format);
        int width = 1, height = 1, channels = 4;    // 安全默认值：加载失败时保持1×1
        stbi_uc* pixels = nullptr;
        bool fallback = false;
        if(data.size() > 0)
        {
            stbi_info_from_memory(data.data(), data.size(), &width, &height, &channels);
            pixels = stbi_load_from_memory(data.data(), data.size(), &width, &height, &channels, targetChannel);   // 这个函数非常慢,10~100ms
        }
        if(!pixels || width <= 0 || height <= 0)   // v2：加载失败兜底1×1品红（loadMaterials踢掉后强制加载暴露的路径）
        {
            width = 1; height = 1;
            fallback = true;
            ENGINE_LOG_WARN("Texture load failed, fallback 1x1: {}", paths[i]);
        }
        uint32_t bufferSize = width * height * sizeof(uint8_t) * targetChannel;

        // bool is16Bit = stbi_is_16_bit_from_memory(data.data(), data.size());
        // bool hdr = stbi_is_hdr_from_memory(data.data(), data.size());
        // uint32_t size = extent.width * extent.height * (uint32_t)path.size() * sizeof(uint32_t);     //RGBA8，4字节每像素

        if (!initRHI)
        {
            initRHI = true;

            extent = { (uint32_t)width, (uint32_t)height, 1 };
            mipLevels = (uint32_t)(std::floor(std::log2(std::max(width, height)))) + 1;

            InitRHI();

            // 先将整个纹理做布局转换
            EngineContext::RHI()->GetImmediateCommand()->TextureBarrier(
                { texture,
                 RESOURCE_STATE_UNDEFINED, RESOURCE_STATE_TRANSFER_DST,
                {TEXTURE_ASPECT_COLOR, 0, mipLevels, 0, arrayLayer} });
        }

        // 逐层拷贝纹理内存
        RHIBufferInfo bufferInfo = {
            .size = bufferSize,
            .memoryUsage = MEMORY_USAGE_CPU_ONLY,
            .type = RESOURCE_TYPE_BUFFER,
            .creationFlag = BUFFER_CREATION_PERSISTENT_MAP
        };
        RHIBufferRef stagingBuffer = EngineContext::RHI()->CreateBuffer(bufferInfo);
        if(fallback)
        {
            // 品红=显眼调试色（1×1×targetChannel）
            uint8_t magenta[16] = { 0xFF, 0x00, 0xFF, 0xFF };
            memcpy(stagingBuffer->Map(), magenta, std::min(bufferSize, (uint32_t)sizeof(magenta)));
        }
        else
        {
            memcpy(stagingBuffer->Map(), pixels, bufferSize);
        }
        EngineContext::RHI()->GetImmediateCommand()->CopyBufferToTexture(stagingBuffer, 0, texture, { TEXTURE_ASPECT_COLOR, 0, i, 1 });

        if(!fallback) stbi_image_free(pixels);
    }

    // 生成mip，转到SRV状态
    EngineContext::RHI()->GetImmediateCommand()->TextureBarrier({texture, 
        RESOURCE_STATE_TRANSFER_DST, RESOURCE_STATE_TRANSFER_SRC, 
                {TEXTURE_ASPECT_COLOR, 0, mipLevels, 0, arrayLayer}});
    EngineContext::RHI()->GetImmediateCommand()->GenerateMips(texture);
    EngineContext::RHI()->GetImmediateCommand()->TextureBarrier({texture, 
        RESOURCE_STATE_TRANSFER_SRC, RESOURCE_STATE_SHADER_RESOURCE, 
                {TEXTURE_ASPECT_COLOR, 0, mipLevels, 0, arrayLayer}});     
    EngineContext::RHI()->GetImmediateCommand()->Flush();

    // 分配bindless，仅当从文件读入时使用
    textureID = EngineContext::RenderResource()->AllocateBindlessID({ 
        .resourceType = RESOURCE_TYPE_TEXTURE, 
        .textureView = textureView}, 
        TextureTypeToBindlessSlot(textureType));
}