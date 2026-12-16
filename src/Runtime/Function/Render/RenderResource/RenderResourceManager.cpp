#include "RenderResourceManager.h"
#include "Core/Util/IndexAlloctor.h"
#include "Function/Global/Definations.h"
#include "Function/Global/EngineContext.h"
#include "Function/Render/RHI/RHIStructs.h"
#include "Function/Render/RenderResource/RenderStructs.h"
#include "Function/Render/RenderResource/Texture.h"
#include "Sampler.h"

#include <cstdint>
#include <memory>

void RenderResourceManager::Init()
{
    for(auto& alloctor : bindlessIDAlloctor) alloctor = IndexAlloctor(MAX_BINDLESS_RESOURCE_SIZE);

    // ★12-14 TDR案修复刀：表1出生态合同——ArrayBuffer不清零（Buffer.h:189构造只建persistent-map，
    //   出生=VMA垃圾），而判决全链以"0xFFFF=未判决"为地基、IndexAlloctor::Release又零校验
    //   （垃圾cell≠FFFF→ReleaseBin(垃圾)→自由表被从未分配索引污染→recipes[cell]越界读→垃圾execSet
    //   →DGC驱动侧死=DEVICE_LOST，VEH栈=驱动模块内AV）。旧SetVerdicts逐调用全量清零实为此合同的
    //   逐块赎买（12-14砍瘦刀误当死功删除→变体B崩溃定罪）；此处一次性烙FFFF（8192×1040×4B≈34MB
    //   单次memset级）后"record零⇒cells全FFFF"不变量才真成立，逐调用清零才真是死功
    {
        uint32_t* cells = (uint32_t*)verdictTableBuffer.buffer->Map();
        for(uint32_t i = 0; i < MAX_PRIMITIVE_SIZE * DGC_BIN_PASS_COUNT * MAX_SECTION_COUNT_PER_COMPONENT; i++) cells[i] = 0xFFFF;
    }

    InitGlobalResources();
    LoadIcons();
}

void RenderResourceManager::Destroy()
{
    
}

uint32_t RenderResourceManager::AllocateBindlessID(const BindlessResourceInfo& resoruceInfo, BindlessSlot slot)
{
    // 全局Bindless分配id
    uint32_t index = bindlessIDAlloctor[slot].Allocate();

    // 更新所有帧（e.g.当前的全部两个帧）的对应描述符绑定信息
    for(auto& resource : perFrameResources)
    {
        resource.poolDescriptorSet->UpdateDescriptor({
            .binding = BindlessSlotToPerFrameBinding(slot),
            .index = index,
            .resourceType = resoruceInfo.resourceType,
            .buffer = resoruceInfo.buffer,
            .textureView = resoruceInfo.textureView,
            .sampler = resoruceInfo.sampler,
            .bufferOffset = resoruceInfo.bufferOffset,
            .bufferRange = resoruceInfo.bufferRange});
    }

    return index;
}

void RenderResourceManager::ReleaseBindlessID(uint32_t id, BindlessSlot slot)
{
    bindlessIDAlloctor[slot].Release(id);
}

void RenderResourceManager::SetRenderGlobalSetting(const RenderGlobalSetting& globalSetting)
{
    RenderGlobalSetting setting = globalSetting;
    setting.icons = iconInfo;
    multiFrameResource.globalSettingBuffer.SetData(setting);
}

void RenderResourceManager::SetCameraInfo(const CameraInfo& cameraInfo)
{
    const uint32_t slot = EngineContext::ThreadPool()->ThreadFrameIndex();
    perFrameResources[slot].cameraBuffer.SetData(cameraInfo);

    // ★期2多视图：主视图=注册表行0（CameraInfo镜像+lodScale CPU烙定+票据窗全额档）。
    // 阴影视图行=期3（点灯6面×N灯注册：面frustum CPU生成+hasHZB=0+lodScale拷主视图=UE
    // SetCullingViewOverrides同款；ShadowSetup.cpp:2695 InPrevHZB=nullptr=阴影无HiZ实证）
    ViewDataRow row = {};
    row.frustum = cameraInfo.frustum;
    row.view = cameraInfo.view;
    row.proj = cameraInfo.proj;
    row.pos = Vec4(cameraInfo.pos.x(), cameraInfo.pos.y(), cameraInfo.pos.z(), 0.0f);
    row.front = Vec4(cameraInfo.front.x(), cameraInfo.front.y(), cameraInfo.front.z(), 0.0f);
    row.near = cameraInfo.near;
    row.lodScale = 0.5f * std::abs(cameraInfo.proj(1, 1)) * float(EngineContext::Render()->GetWindowsExtent().height) / 1.0f;   // maxPixelsPerEdge旋钮=1.0（ClusterCullPush同款口径）
    row.ticketBase = ViewTicketBase(0);
    row.ticketCap = ViewTicketCap(0);
    row.flags = 0x1u;       // bit0=hasHZB（主视图吃上帧DEPTH_PYRAMID[1]）
    row.hzbIndex = 1;
    perFrameResources[slot].viewRegistryBuffer.SetData(&row, sizeof(ViewDataRow), 0);

    // ★RT票据化刀：RT视图=注册表行1——RT域接C层视图消费者（TLASUpdatePass前置切割链的票据源）。
    // 剔除体积=全量保守（双disable旗住行flags bit2/bit3=行自描述，shader零push耦合）：
    // UE实锤=RT位图独立于视锥（SceneVisibility.cpp:912-917）+culling mode默认Disabled
    // （RayTracingInstanceCulling.cpp:22-30）——TLAS服务RT阴影光线（朝太阳=屏外遮挡体必须留）。
    // bit1=RT语义旗（票据过滤=rtCard INVALID跳过，UE HasRayTracingRepresentation→Exclude同位）；
    // 相机派生量照抄主视图（demand error仍用主相机=UE reference view同款）
    ViewDataRow rtRow = row;    // 派生量逐字段镜像行0（frustum/proj/pos/front/near/lodScale）
    rtRow.ticketBase = ViewTicketBase(RT_CULL_VIEW_ID);
    rtRow.ticketCap = ViewTicketCap(RT_CULL_VIEW_ID);
    rtRow.flags = 0x2u | 0x4u | 0x8u;   // bit1=RT过滤+bit2=禁视锥+bit3=禁遮挡（hasHZB=0）
    rtRow.hzbIndex = 0;
    perFrameResources[slot].viewRegistryBuffer.SetData(&rtRow, sizeof(ViewDataRow), RT_CULL_VIEW_ID * sizeof(ViewDataRow));
    perFrameResources[slot].viewCount = RT_CULL_VIEW_ID + 1;
}

void RenderResourceManager::SetDirectionalLightInfo(const DirectionalLightInfo& info)
{
    LightInfoGPU slot = {};
    slot.position_range = Vec4(0.0f, 0.0f, 0.0f, 0.0f);
    slot.radiance_type  = Vec4(info.color.x() * info.intencity, info.color.y() * info.intencity,
                               info.color.z() * info.intencity, LightFlagsF(0u /*DIRECTIONAL*/ | (info.castShadow != 0 ? 0x100u : 0u)));
    slot.mainDirection_id = Vec4(info.dir.x(), info.dir.y(), info.dir.z(), float(info.lightID));
    slot.geometry       = Vec4(0.0f /*tanHalfAngle*/, info.fogScattering, 0.0f, 0.0f);
    perFrameResources[EngineContext::ThreadPool()->ThreadFrameIndex()].lightBuffer.SetData(
        &slot, sizeof(LightInfoGPU), LIGHT_SLOT_OFFSET);
}

void RenderResourceManager::SetPointLightInfo(const PointLightInfo& info, uint32_t gpuSlot)
{
    LightInfoGPU slot = {};
    slot.position_range = Vec4(info.pos.x(), info.pos.y(), info.pos.z(), info.far);
    slot.radiance_type  = Vec4(info.color.x() * info.intencity, info.color.y() * info.intencity,
                               info.color.z() * info.intencity, LightFlagsF(1u /*POINT*/ | (info.castShadow != 0 ? 0x100u : 0u)));
    slot.mainDirection_id = Vec4(0.0f, 0.0f, 0.0f, float(info.lightID));
    slot.geometry       = Vec4(0.0f /*tanHalfAngle*/, info.fogScattering, 0.0f, 0.0f);
    perFrameResources[EngineContext::ThreadPool()->ThreadFrameIndex()].lightBuffer.SetData(
        &slot, sizeof(LightInfoGPU), LIGHT_SLOT_OFFSET + gpuSlot * sizeof(LightInfoGPU));
}

void RenderResourceManager::SetVolumeLightInfo(const VolumeLightInfo& volumeLightInfo, uint32_t volumeLightID)
{
}

void RenderResourceManager::SetVolumeLightSetting(uint32_t volumeLightCnt, const uint32_t* volumeLightIDs)
{
}

void RenderResourceManager::SetVolumeLightTextures(const VolumeLightTextures& volumeLightTextures, uint32_t volumeLightID)
{
}

void RenderResourceManager::SetLightSetting(const LightSetting& lightSetting)
{
    perFrameResources[EngineContext::ThreadPool()->ThreadFrameIndex()].lightBuffer.SetData(
        &lightSetting, 
        sizeof(LightSetting), 
        LIGHT_SETTING_OFFSET);
}

void RenderResourceManager::SetMaterialInfo(const MaterialInfo& materialInfo, uint32_t materialID)
{
    multiFrameResource.materialBuffer.SetData(materialInfo, materialID);
}

// SetMeshCardInfos已随SC退役
void RenderResourceManager::SetVertexInfo(const VertexInfo& vertexInfo, uint32_t vertexID)
{
    multiFrameResource.vertexBuffer.SetData(vertexInfo, vertexID);
}

void RenderResourceManager::SetRTRecordBuffer(RHIBufferRef buffer)
{
    // v2RT记录表buffer回注（manager Init后调用；布局条目已含b29，此处补描述符）
    for(auto& resource : perFrameResources)
        resource.poolDescriptorSet->UpdateDescriptor({
            .binding = SET1_BINDING_RT_RECORD,
            .index = 0,
            .resourceType = RESOURCE_TYPE_RW_BUFFER,
            .buffer = buffer});
}

void RenderResourceManager::BindPrimitiveInstanceBuffer(uint32_t frameSlot, RHIBufferRef buffer)
{
    // B账本（PRIMITIVE_INSTANCES）回注（12-05实例层归位时称OBJECTS：buffer迁RMM，本管Init序先于RMM构造——b30同款延迟回注，逐帧槽各自绑定）
    perFrameResources[frameSlot].poolDescriptorSet->UpdateDescriptor({
        .binding = SET1_BINDING_PRIMITIVE_INSTANCES,
        .index = 0,
        .resourceType = RESOURCE_TYPE_RW_BUFFER,
        .buffer = buffer});
}

void RenderResourceManager::BindPrimitiveBuffer(uint32_t frameSlot, RHIBufferRef buffer)
{
    // ★拆分刀12-12：A账本独立回注（b31——RMM::Init逐帧槽，BindPrimitiveInstanceBuffer同款延迟回注）
    perFrameResources[frameSlot].poolDescriptorSet->UpdateDescriptor({
        .binding = SET1_BINDING_PRIMITIVES,
        .index = 0,
        .resourceType = RESOURCE_TYPE_RW_BUFFER,
        .buffer = buffer});
}

void RenderResourceManager::SetGizmoDataCommand(void* data, int size)
{
    perFrameResources[EngineContext::ThreadPool()->ThreadFrameIndex()].gizmoBuffer.SetData(
        data,
        size * sizeof(RHIIndexedIndirectCommand),
        0);    
}

// GetMeshCardReadback已随SC退役
RHIShaderRef RenderResourceManager::GetOrCreateRHIShader(const std::string& path, ShaderFrequency frequency, const std::string& entry)
{
    auto iter = shaderMap.find(path);
    if(iter != shaderMap.end()) return iter->second;
    
    std::vector<uint8_t> code;
    EngineContext::File()->LoadBinary(path, code);

    // 去掉.spv扩展、保留一级父目录（如"restir_gi/lighting"）
    std::string debugName = path.substr(0, path.rfind('.'));
    size_t slash = debugName.rfind('/');
    if (slash != std::string::npos)
    {
        size_t slash2 = debugName.rfind('/', slash - 1);
        debugName = debugName.substr(slash2 + 1);    
    }

    RHIShaderInfo shaderInfo = {
        .entry = entry,
        .frequency = frequency,
        .code = code,
        .debugName = debugName
    };
    RHIShaderRef shader = EngineContext::RHI()->CreateShader(shaderInfo);

    shaderMap.emplace(path, shader);
    return shader;
}

RHIBufferRef RenderResourceManager::GetTileLightsBuffer()
{
    return perFrameResources[EngineContext::ThreadPool()->ThreadFrameIndex()].tileLightsBuffer.buffer;
}

RHIBufferRef RenderResourceManager::GetGizmoDataBuffer()
{
    return perFrameResources[EngineContext::ThreadPool()->ThreadFrameIndex()].gizmoBuffer.buffer;
}

RHIDescriptorSetRef RenderResourceManager::GetPerFrameDescriptorSet()
{
    return perFrameResources[EngineContext::ThreadPool()->ThreadFrameIndex()].descriptorSet;
}

RHIDescriptorSetRef RenderResourceManager::GetPoolDescriptorSet()
{
    return perFrameResources[EngineContext::ThreadPool()->ThreadFrameIndex()].poolDescriptorSet;
}

RHITextureRef RenderResourceManager::GetStableHDRColorTexture(uint32_t slot)
{
    // 语义槽(0=本帧,1=上一帧) → 物理槽：本帧TAA直写physical[parity]，上帧残留physical[parity^1]
    return multiFrameResource.stableHDRColorTexture[EngineContext::CurrentFrameIndex() ^ slot]->texture;
}

void RenderResourceManager::InitGlobalResources()
{
    Extent2D windowExtent = EngineContext::Render()->GetWindowsExtent();

    RHIRootSignatureInfo info = {};
    info.AddEntry({0, SET0_BINDING_GLOBAL_SETTING, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})
        //.AddEntry({0, SET1_BINDING_TLAS, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RAY_TRACING})
        .AddEntry({0, SET0_BINDING_CAMERA, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_UNIFORM_BUFFER});     


    perFrameRootSignature = EngineContext::RHI()->CreateRootSignature(info);
    for(auto& resource : perFrameResources) resource.descriptorSet = perFrameRootSignature->CreateDescriptorSet(0);

    // 全局采样器上提创建：bindless RS的静态采样器声明需要句柄（set1创建期播种，见下）；
    // 原建于multiFrameResource块内、晚于RS构建，声明即绑定后须先于此处存在
    multiFrameResource.samplers.push_back(std::make_shared<Sampler>(
        ADDRESS_MODE_CLAMP_TO_EDGE,
        FILTER_TYPE_LINEAR,
        MIPMAP_MODE_LINEAR,
        0.0f));

    multiFrameResource.samplers.push_back(std::make_shared<Sampler>(
        ADDRESS_MODE_REPEAT,
        FILTER_TYPE_LINEAR,
        MIPMAP_MODE_LINEAR,
        0.0f));

    multiFrameResource.samplers.push_back(std::make_shared<Sampler>(
        ADDRESS_MODE_CLAMP_TO_EDGE,
        FILTER_TYPE_LINEAR,
        MIPMAP_MODE_NEAREST,
        0.0f,
        SAMPLER_REDUCTION_MODE_MIN));

    multiFrameResource.samplers.push_back(std::make_shared<Sampler>(
        ADDRESS_MODE_CLAMP_TO_EDGE,
        FILTER_TYPE_LINEAR,
        MIPMAP_MODE_NEAREST,
        0.0f,
        SAMPLER_REDUCTION_MODE_MAX));

    multiFrameResource.samplers.push_back(std::make_shared<Sampler>(
        ADDRESS_MODE_REPEAT,
        FILTER_TYPE_NEAREST,
        MIPMAP_MODE_NEAREST,
        0.0f));

    multiFrameResource.samplers.push_back(std::make_shared<Sampler>(
        ADDRESS_MODE_CLAMP_TO_EDGE,
        FILTER_TYPE_NEAREST,
        MIPMAP_MODE_NEAREST,
        0.0f));

    RHIRootSignatureInfo bindlessInfo = {};
    // set1的TLAS条目退役——set1回归"帧初齐装/序无关"契约纯集（本案审计结论：TLAS是唯一违规成员）
    bindlessInfo.AddEntry({1, SET1_BINDING_PRIMITIVE_INSTANCES, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})
                .AddEntry({1, SET1_BINDING_PRIMITIVES, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})   // ★拆分刀12-12：A账本独立块（BindPrimitiveBuffer延迟回注）
                .AddEntry({1, SET1_BINDING_RT_RECORD, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})
                .AddEntry({1, SET1_BINDING_NANITE_OVERRIDE, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})
                .AddEntry({1, SET1_BINDING_SKYBOX_IBL, 2, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE_CUBE})
                // 三段⑥退役：SET1_BINDING_STBN（64×纹理数组）随STBN链路删除
                .AddEntry({1, SET1_BINDING_MATERIAL, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})
                .AddEntry({1, SET1_BINDING_LIGHT, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})
                // SET1_BINDING_MESH_CARD已随SC退役
                .AddEntry({1, SET1_BINDING_VERTEX, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})
                .AddEntry({1, SET1_BINDING_BINDLESS_POSITION, MAX_BINDLESS_RESOURCE_SIZE, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})
                .AddEntry({1, SET1_BINDING_BINDLESS_NORMAL, MAX_BINDLESS_RESOURCE_SIZE, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})
                .AddEntry({1, SET1_BINDING_BINDLESS_TANGENT, MAX_BINDLESS_RESOURCE_SIZE, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})
                .AddEntry({1, SET1_BINDING_BINDLESS_TEXCOORD, MAX_BINDLESS_RESOURCE_SIZE, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})
                .AddEntry({1, SET1_BINDING_BINDLESS_COLOR, MAX_BINDLESS_RESOURCE_SIZE, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})
                .AddEntry({1, SET1_BINDING_BINDLESS_BONE_INDEX, MAX_BINDLESS_RESOURCE_SIZE, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})
                .AddEntry({1, SET1_BINDING_BINDLESS_BONE_WEIGHT, MAX_BINDLESS_RESOURCE_SIZE, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})
                .AddEntry({1, SET1_BINDING_BINDLESS_ANIMATION, MAX_BINDLESS_RESOURCE_SIZE, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})
                .AddEntry({1, SET1_BINDING_BINDLESS_INDEX, MAX_BINDLESS_RESOURCE_SIZE, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})
                .AddEntry({1, SET1_BINDING_BINDLESS_SAMPLER, MAX_BINDLESS_RESOURCE_SIZE, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_SAMPLER})
                .AddEntry({1, SET1_BINDING_BINDLESS_TEXTURE_1D, MAX_BINDLESS_RESOURCE_SIZE, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})
                .AddEntry({1, SET1_BINDING_BINDLESS_TEXTURE_1D_ARRAY, MAX_BINDLESS_RESOURCE_SIZE, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})
                .AddEntry({1, SET1_BINDING_BINDLESS_TEXTURE_2D, MAX_BINDLESS_RESOURCE_SIZE, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})
                .AddEntry({1, SET1_BINDING_BINDLESS_TEXTURE_2D_ARRAY, MAX_BINDLESS_RESOURCE_SIZE, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})
                .AddEntry({1, SET1_BINDING_BINDLESS_TEXTURE_CUBE, MAX_BINDLESS_RESOURCE_SIZE, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})
                .AddEntry({1, SET1_BINDING_BINDLESS_TEXTURE_3D, MAX_BINDLESS_RESOURCE_SIZE, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})
                .AddEntry({1, SET1_BINDING_SOBOL, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})
                .AddEntry({1, SET1_BINDING_SCRAMBLING_TILE, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})
                .AddEntry({1, SET1_BINDING_RANKING_TILE, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE});

    for (uint32_t i = 0; i < multiFrameResource.samplers.size(); i++)
        bindlessInfo.AddStaticSampler({1, SET1_BINDING_BINDLESS_SAMPLER, i, multiFrameResource.samplers[i]->sampler});

    bindlessRootSignature = EngineContext::RHI()->CreateRootSignature(bindlessInfo);
    for(auto& resource : perFrameResources) resource.poolDescriptorSet = bindlessRootSignature->CreateDescriptorSet(1);

    RHIRootSignatureInfo set2Info = {};
    set2Info
        // 共享域 0-13（跨pass语义槽）
        .AddEntry({2, SET2_BINDING_LIGHT_CLUSTER_GRID,          1,     SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})    
        .AddEntry({2, SET2_BINDING_LIGHT_CLUSTER_INDEX,         1,     SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})     
        .AddEntry({2, SET2_BINDING_HISTORY_DEPTH,               2,     SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})       
        .AddEntry({2, SET2_BINDING_HISTORY_DEPTH_PYRAMID,       2,     SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})       
        .AddEntry({2, SET2_BINDING_HISTORY_VELOCITY,            1,     SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})       
        .AddEntry({2, SET2_BINDING_HISTORY_PRIMITIVE_INSTANCE_ID,           2,     SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})
        .AddEntry({2, SET2_BINDING_GIZMO_DRAW_DATA,             1,     SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})
        .AddEntry({2, SET2_BINDING_CLUSTER_DRAW_INFOS_READ,     1,     SHADER_FREQUENCY_ALL, RESOURCE_TYPE_BUFFER})
        // mesh剔除域
        .AddEntry({2, SET2_BINDING_MESH_DGC_DRAW_COMMANDS, 1024,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})
        .AddEntry({2, SET2_BINDING_CLUSTER_DGC_DRAW_DATAS, 1024,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})
        .AddEntry({2, SET2_BINDING_CLUSTER_DGC_DRAW_COMMANDS, 1024, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})
        .AddEntry({2, SET2_BINDING_CLUSTER_DGC_GROUP_DATAS, 1024, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})
        // G-Buffer域 
        .AddEntry({2, SET2_BINDING_GBUFFER_DIFFUSE_METALLIC,      1,   SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})       
        .AddEntry({2, SET2_BINDING_GBUFFER_NORMAL_ROUGHNESS,      1,   SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})       
        .AddEntry({2, SET2_BINDING_GBUFFER_EMISSION,              1,   SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})       
        .AddEntry({2, SET2_BINDING_GBUFFER_SPECULAR_F0_ROUGHNESS, 1,   SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})       
        .AddEntry({2, SET2_BINDING_GBUFFER_GEOMETRIC_NORMAL_AO,   1,   SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})       
        .AddEntry({2, SET2_BINDING_GBUFFER_IOR,                   1,   SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})       
        .AddEntry({2, SET2_BINDING_REPROJECTION_RESULT,           1,   SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})       
        .AddEntry({2, SET2_BINDING_FINAL_COLOR,                   1,   SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})    
        .AddEntry({2, SET2_BINDING_DI_DIFFUSE_COLOR,              1,   SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})   
        .AddEntry({2, SET2_BINDING_DI_SPECULAR_COLOR,             1,   SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})   
        // DDGI域 
        // 后处理通用域 
        .AddEntry({2, SET2_BINDING_IN_COLOR,                 2,     SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})       
        .AddEntry({2, SET2_BINDING_OUT_COLOR,                1,     SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})    
        .AddEntry({2, SET2_BINDING_POSTPROCESS_OUT,          1,     SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})    
        .AddEntry({2, SET2_BINDING_EXPOSURE_DATA,            1,     SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})    
        .AddEntry({2, SET2_BINDING_IN_TEX_ARRAY,             6,     SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})       
        .AddEntry({2, SET2_BINDING_OUT_TEX_ARRAY,            6,     SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})    
        .AddEntry({2, SET2_BINDING_BRDF_LUT,                 1,     SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})       
        // 金字塔/深度域 45-46
        .AddEntry({2, SET2_BINDING_DEPTH_PYRAMID_LAST_MIP,   1,     SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})      
        .AddEntry({2, SET2_BINDING_DEPTH_PYRAMID_CURRENT_MIP, 1,    SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})    
        // ReSTIR DI域 
        .AddEntry({2, SET2_BINDING_RESTIR_DI_SETTING,        1,     SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})     
        .AddEntry({2, SET2_BINDING_RESTIR_DI_RESERVOIRS,     1,     SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})    
        .AddEntry({2, SET2_BINDING_RESTIR_DI_PREV_RESERVOIRS, 1,    SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})     
        .AddEntry({2, SET2_BINDING_RESTIR_DI_RESULT_RESERVOIRS, 1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})     
        // ReSTIR GI域 
        .AddEntry({2, SET2_BINDING_RESTIR_GI_SETTING,        1,     SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})     
        .AddEntry({2, SET2_BINDING_RESTIR_GI_RESERVOIRS,     1,     SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})     
        .AddEntry({2, SET2_BINDING_RESTIR_GI_PREV_RESERVOIRS, 1,    SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})     
        .AddEntry({2, SET2_BINDING_RESTIR_GI_RESULT_RESERVOIRS, 1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})     
        .AddEntry({2, SET2_BINDING_GI_DIFFUSE_COLOR,         1,     SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})    
        .AddEntry({2, SET2_BINDING_GI_SPECULAR_COLOR,        1,     SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})    
        // SSSR域 
        .AddEntry({2, SET2_BINDING_SSSR_HIT_RESULT,          1,     SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})
        .AddEntry({2, SET2_BINDING_SSSR_HIT_COLOR,           1,     SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})
        .AddEntry({2, SET2_BINDING_SSSR_PDF,                 1,     SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})
        .AddEntry({2, SET2_BINDING_SSSR_RESOLVE,             1,     SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})
        .AddEntry({2, SET2_BINDING_SSSR_HISTORY,             1,     SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})    
        .AddEntry({2, SET2_BINDING_SSSR_IN_COLOR_PYRAMID,    1,     SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})
        .AddEntry({2, SET2_BINDING_SSSR_REPROJECTION_RESULT, 1,     SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})
        // SVGF域 
        .AddEntry({2, SET2_BINDING_SVGF_HISTORY_GBUFFER_NORMAL,  1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})
        .AddEntry({2, SET2_BINDING_SVGF_HISTORY_MOMENTS,         1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})
        .AddEntry({2, SET2_BINDING_SVGF_CURRENT_MOMENTS,         1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})
        .AddEntry({2, SET2_BINDING_SVGF_HISTORY_COLOR_VARIANCE,  1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})
        .AddEntry({2, SET2_BINDING_SVGF_CURRENT_COLOR_VARIANCE,  2,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})
        // SurfaceCache域 69-74已随SC退役
        // NRD wrapper域 
        .AddEntry({2, SET2_BINDING_NRD_VIEW_Z,                    1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})
        .AddEntry({2, SET2_BINDING_NRD_NORMAL,                    1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})
        .AddEntry({2, SET2_BINDING_NRD_OUT_DIFFUSE,               1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})
        .AddEntry({2, SET2_BINDING_NRD_OUT_SPECULAR,              1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})
        // pass私有 79-97
        .AddEntry({2, SET2_BINDING_TAA_CURRENT_COLOR,             1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})       
        .AddEntry({2, SET2_BINDING_TAA_HISTORY_COLOR,             1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})       
        .AddEntry({2, SET2_BINDING_TAA_REPROJECTION_RESULT,       1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})       
        .AddEntry({2, SET2_BINDING_TAA_OUT_COLOR,                 1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})   
        .AddEntry({2, SET2_BINDING_TAA_HISTORY_OUT,               1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})    
        .AddEntry({2, SET2_BINDING_REPROJECTION_CURRENT_NORMAL,   1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})       
        .AddEntry({2, SET2_BINDING_REPROJECTION_HISTORY_NORMAL,   1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})      
        .AddEntry({2, SET2_BINDING_REPROJECTION_RESULT_OUT,       1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})    
        .AddEntry({2, SET2_BINDING_FOG_VOXEL_CURRENT,             1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})    
        .AddEntry({2, SET2_BINDING_FOG_VOXEL_HISTORY,             1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})    
        .AddEntry({2, SET2_BINDING_FOG_VOXEL_INTEGRATED,          1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})    
        .AddEntry({2, SET2_BINDING_FOG_VOXEL_OUT,                 1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})    
        .AddEntry({2, SET2_BINDING_CLIPMAP_A,                     1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})    
        .AddEntry({2, SET2_BINDING_CLIPMAP_B,                     1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})    
        .AddEntry({2, SET2_BINDING_CLIPMAP_C,                     1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})   
        .AddEntry({2, SET2_BINDING_RTB_A,                         1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})    
        .AddEntry({2, SET2_BINDING_PT_A,                          1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})    
        .AddEntry({2, SET2_BINDING_PT_B,                          1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})    
        .AddEntry({2, SET2_BINDING_IBL_A,                         1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})
        // ReSTIR DI G-Buffer RW读槽 
        .AddEntry({2, SET2_BINDING_RESTIR_DI_GBUFFER_DIFFUSE,   1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})
        .AddEntry({2, SET2_BINDING_RESTIR_DI_GBUFFER_NORMAL,     1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})
        .AddEntry({2, SET2_BINDING_RESTIR_DI_GBUFFER_EMISSION,   1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})
        .AddEntry({2, SET2_BINDING_RESTIR_DI_GBUFFER_SPECF0,     1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})
        .AddEntry({2, SET2_BINDING_TILE_LIGHTS,                  1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})
        .AddEntry({2, SET2_BINDING_BIN_LIGHT_MASKS,              1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER})    // 已退役空条目
        // 太阳直射SIGMA域 1
        .AddEntry({2, SET2_BINDING_SUN_DIRECT_COLOR,             1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE})
        .AddEntry({2, SET2_BINDING_SUN_DIRECT_TEX,               1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})
        .AddEntry({2, SET2_BINDING_SUN_SHADOW_DENOISED,          1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE})
        .AddEntry({2, SET2_BINDING_SUN_TRANSLUCENCY,             1,  SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE});

#if ENABLE_RAY_TRACING
    // AS描述符槽——set2声明=边=屏障=跨队列wait=描述符五合一
    set2Info.AddEntry({2, SET2_BINDING_TLAS, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RAY_TRACING});
#endif

    // Nanite全局资源槽（manager上传；遍历pass读）+材质命令LUT（MeshPass喂数）
    // ★刀5：b109/b113两槽退役（GLSL块删+边撤）——RS条目池爆前科不删，槽号留空不复用
    set2Info.AddEntry({2, SET2_BINDING_NANITE_INSTANCE_TABLE, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER});
    set2Info.AddEntry({2, SET2_BINDING_NANITE_PAGES, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER});
    set2Info.AddEntry({2, SET2_BINDING_NANITE_HIERARCHY_NODES, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER});
    set2Info.AddEntry({2, SET2_BINDING_NANITE_HIERARCHY_ATTACHED, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER});
    set2Info.AddEntry({2, SET2_BINDING_NANITE_CLUSTER_INSTANCE_LISTS, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER});
    set2Info.AddEntry({2, SET2_BINDING_NANITE_ASSET_TABLE, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER});   // ★刀5：nanite资产表（{rootCount,roots[16]}×行，RNM上传期烙死）
    // 帧首剔除链刀6软光栅三件（b139/140/141 CANDIDATES/RESOLVE_FLAGS/VIS_BUFFER）已12-13清尸刀退役——
    // 软光栅vis路线12-12撤销（UE考古定案：软光栅=着色vis buffer服务不承担遮挡），vis_raster.comp/resolve.comp同删
    // SET2_BINDING_NANITE_VISBUFFER(b114)已随UE对齐刀退役（12-05清尾刀删名删条目；槽号留空不复用）
    // traversal薄顶盖喂数五槽（地址表/页簇基=加载期静态；refs/infos/区域基=帧槽buffer）
    set2Info.AddEntry({2, SET2_BINDING_NANITE_CLAS_ADDRESSES, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER});
    set2Info.AddEntry({2, SET2_BINDING_NANITE_CLAS_PAGE_BASES, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER});
    set2Info.AddEntry({2, SET2_BINDING_NANITE_THIN_CAP_REFS, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER});
    set2Info.AddEntry({2, SET2_BINDING_NANITE_THIN_CAP_INFOS, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER});
    set2Info.AddEntry({2, SET2_BINDING_NANITE_THIN_CAP_REGION_BASES, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER});
    set2Info.AddEntry({2, SET2_BINDING_CLAS_SELF_TEST_OUT, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER});   // 刀3步2病理阶梯探针结果（b120）

    // GPU链地址回流三槽（patch CS=TLASUpdatePass专属消费者）
    set2Info.AddEntry({2, SET2_BINDING_THIN_CAP_WRITEBACK, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER});
    set2Info.AddEntry({2, SET2_BINDING_TLAS_INSTANCE_BUFFER, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER});
    set2Info.AddEntry({2, SET2_BINDING_INSTANCE_MODEL_ROWS, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER});

    // RT切割域四槽（12-05刀b三槽+刀c注册范围表；★12-16票据化刀：b125/126/128退役空洞——
    //   走树入口迁C层RT票据窗，RS条目留=池爆前科纪律；b127误差行=唯一活槽）
    set2Info.AddEntry({2, SET2_BINDING_RT_CUT_DESCRIPTORS, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER});
    set2Info.AddEntry({2, SET2_BINDING_RT_CUT_ROOTS, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER});
    set2Info.AddEntry({2, SET2_BINDING_RT_CUT_ERRORS, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER});
    set2Info.AddEntry({2, SET2_BINDING_RT_CUT_REG_RANGES, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER});

    // 帧首剔除链刀2：判决表/配方表（CPU循环1/2写、合成CS读——消费pass经RDG Import绑定）
    set2Info.AddEntry({2, SET2_BINDING_BIN_VERDICT_TABLE, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER});
    set2Info.AddEntry({2, SET2_BINDING_BIN_RECIPE_TABLE, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER});

    // 帧首剔除链刀3：C层票据三件（PrimitiveCullPass独占写者；消费者=刀4合成/刀5走树）
    set2Info.AddEntry({2, SET2_BINDING_PRIMITIVE_CULL_LIST, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER});
    set2Info.AddEntry({2, SET2_BINDING_CULL_TICKETS, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER});
    set2Info.AddEntry({2, SET2_BINDING_CULL_META, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER});

    // ★期2多视图：剔除视图注册表（SetCameraInfo钩子烙行；C实例剔除/簇级走树/消费窗按viewId读）
    set2Info.AddEntry({2, SET2_BINDING_VIEW_REGISTRY, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER});

    // caseA剔除计数头（12-06自DATAS独立：CPU commit写+GPU culling计数写+DGC gen读——边语义分离）
    set2Info.AddEntry({2, SET2_BINDING_MESH_DGC_META, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER});

    // 簇段批元数据——x1024元素分址（stream沿用b18身份）
    set2Info.AddEntry({2, SET2_BINDING_CLUSTER_DGC_META, 1024, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_BUFFER});

    // Present编码域（12-07透光实验刀：present收口encode，UI bleed获compositor同款放大）
    set2Info.AddEntry({2, SET2_BINDING_PRESENT_LINEAR_IN, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_TEXTURE});
    set2Info.AddEntry({2, SET2_BINDING_PRESENT_ENCODED_OUT, 1, SHADER_FREQUENCY_ALL, RESOURCE_TYPE_RW_TEXTURE});

    set2RootSignature = EngineContext::RHI()->CreateRootSignature(set2Info);

    // 初始化全局资源，部分直接在声明时就默认创建了
    // multiFrameResource
    {
        multiFrameResource.skyboxIBLTexuture[0] = std::make_shared<Texture>(
            TEXTURE_TYPE_CUBE, 
            EngineContext::Render()->GetHdrColorFormat(),
            Extent3D(DIFFUSE_IBL_SIZE, DIFFUSE_IBL_SIZE, 1),
            6, 1);

        multiFrameResource.skyboxIBLTexuture[1] = std::make_shared<Texture>( 
            TEXTURE_TYPE_CUBE, 
            EngineContext::Render()->GetHdrColorFormat(),
            Extent3D(SPECULAR_IBL_SIZE, SPECULAR_IBL_SIZE, 1),
            6, 0);  // mip为0自动生成全mip

        multiFrameResource.depthTexture[0] = std::make_shared<Texture>( 
            TEXTURE_TYPE_2D, 
            EngineContext::Render()->GetDepthFormat(),
            Extent3D(windowExtent.width, windowExtent.height, 1),
            1, 1);

        multiFrameResource.depthTexture[1] = std::make_shared<Texture>( 
            TEXTURE_TYPE_2D, 
            EngineContext::Render()->GetDepthFormat(),
            Extent3D(windowExtent.width, windowExtent.height, 1),
            1, 1);

        multiFrameResource.depthPyramidTexture[0] = std::make_shared<Texture>( 
            TEXTURE_TYPE_2D, 
            FORMAT_R32_SFLOAT,     
            Extent3D(windowExtent.width, windowExtent.height, 1),
            1, 0);  // mip为0自动生成全mip

        multiFrameResource.depthPyramidTexture[1] = std::make_shared<Texture>( 
            TEXTURE_TYPE_2D, 
            FORMAT_R32_SFLOAT,
            Extent3D(windowExtent.width, windowExtent.height, 1),
            1, 0);  // mip为0自动生成全mip

        multiFrameResource.velocityTexture = std::make_shared<Texture>(
            TEXTURE_TYPE_2D,
            FORMAT_R16G16B16A16_SFLOAT,  // 刀A：R32G32→RGBA16F（带宽/显存零差），z=viewZ深度差喂NRD 2.5D路径
            Extent3D(windowExtent.width, windowExtent.height, 1),
            1, 1, std::initializer_list<QueueType>{ QUEUE_TYPE_GRAPHICS, QUEUE_TYPE_COMPUTE });

        // Sobol-BND组3：Heitz原版LUT的CSV无损转PNG；必须显式UNORM——单路径构造器默认SRGB，解码会毁整数
        multiFrameResource.sobolTexture = std::make_shared<Texture>(
            "Asset/BuildIn/Texture/SobolBND/sobol_256spp_256d.png", FORMAT_R8G8B8A8_UNORM);
        multiFrameResource.scramblingTileTexture = std::make_shared<Texture>(
            "Asset/BuildIn/Texture/SobolBND/scramblingTile.png", FORMAT_R8G8B8A8_UNORM);
        multiFrameResource.rankingTileTexture = std::make_shared<Texture>(
            "Asset/BuildIn/Texture/SobolBND/rankingTile.png", FORMAT_R8G8B8A8_UNORM);

        multiFrameResource.primitiveInstanceIDTexture[0] = std::make_shared<Texture>( 
            TEXTURE_TYPE_2D, 
            FORMAT_R32_UINT,
            Extent3D(windowExtent.width, windowExtent.height, 1),
            1, 1);

        multiFrameResource.primitiveInstanceIDTexture[1] = std::make_shared<Texture>(
            TEXTURE_TYPE_2D,
            FORMAT_R32_UINT,
            Extent3D(windowExtent.width, windowExtent.height, 1),
            1, 1);

        multiFrameResource.gbufferNormalTexture[0] = std::make_shared<Texture>(
            TEXTURE_TYPE_2D,
            FORMAT_R8G8B8A8_UNORM,     // 拼积木布局：八面体2×12位拼进RGB（位模式，非符号量），A=specF
            Extent3D(windowExtent.width, windowExtent.height, 1),
            1, 1);

        multiFrameResource.gbufferNormalTexture[1] = std::make_shared<Texture>(
            TEXTURE_TYPE_2D,
            FORMAT_R8G8B8A8_UNORM,     // 历史对同格式（copy pass两端必须一致）
            Extent3D(windowExtent.width, windowExtent.height, 1),
            1, 1);

        // gbufferIORTexture已退役：IOR槽归GBufferThinPass瞬态创建（RDG名"G-Buffer IOR"）

        multiFrameResource.stableHDRColorTexture[0] = std::make_shared<Texture>(
            TEXTURE_TYPE_2D,
            EngineContext::Render()->GetHdrColorFormat(),
            Extent3D(windowExtent.width, windowExtent.height, 1),
            1, 1);

        multiFrameResource.stableHDRColorTexture[1] = std::make_shared<Texture>(
            TEXTURE_TYPE_2D,
            EngineContext::Render()->GetHdrColorFormat(),
            Extent3D(windowExtent.width, windowExtent.height, 1),
            1, 1);

    }

    for(auto& resource : perFrameResources)
    {
        resource.descriptorSet->UpdateDescriptor({
            .binding = SET0_BINDING_GLOBAL_SETTING,
            .index = 0,
            .resourceType = RESOURCE_TYPE_RW_BUFFER,
            .buffer = multiFrameResource.globalSettingBuffer.buffer});

        resource.descriptorSet->UpdateDescriptor({
            .binding = SET0_BINDING_CAMERA,
            .index = 0,
            .resourceType = RESOURCE_TYPE_UNIFORM_BUFFER,
            .buffer = resource.cameraBuffer.buffer});

        // SET1_BINDING_OBJECT已随12-05实例层归位刀迁RMM——BindPrimitiveInstanceBuffer延迟回注（RMM::Init逐帧槽）

        // SET1_BINDING_MESH_CARD描述符已随SC退役

        resource.poolDescriptorSet->UpdateDescriptor({
            .binding = SET1_BINDING_MATERIAL,
            .index = 0,
            .resourceType = RESOURCE_TYPE_RW_BUFFER,
            .buffer = multiFrameResource.materialBuffer.buffer});

        resource.poolDescriptorSet->UpdateDescriptor({
            .binding = SET1_BINDING_LIGHT,
            .index = 0,
            .resourceType = RESOURCE_TYPE_RW_BUFFER,
            .buffer = resource.lightBuffer.buffer});

        resource.poolDescriptorSet->UpdateDescriptor({
            .binding = SET1_BINDING_SKYBOX_IBL,
            .index = 0,
            .resourceType = RESOURCE_TYPE_TEXTURE,
            .textureView = multiFrameResource.skyboxIBLTexuture[0]->textureView});

        resource.poolDescriptorSet->UpdateDescriptor({
            .binding = SET1_BINDING_SKYBOX_IBL,
            .index = 1,
            .resourceType = RESOURCE_TYPE_TEXTURE,
            .textureView = multiFrameResource.skyboxIBLTexuture[1]->textureView});

        // Sobol-BND组3：三张LUT常驻（texelFetch直读，采样器无关）
        resource.poolDescriptorSet->UpdateDescriptor({
            .binding = SET1_BINDING_SOBOL,
            .index = 0,
            .resourceType = RESOURCE_TYPE_TEXTURE,
            .textureView = multiFrameResource.sobolTexture->textureView });
        resource.poolDescriptorSet->UpdateDescriptor({
            .binding = SET1_BINDING_SCRAMBLING_TILE,
            .index = 0,
            .resourceType = RESOURCE_TYPE_TEXTURE,
            .textureView = multiFrameResource.scramblingTileTexture->textureView });
        resource.poolDescriptorSet->UpdateDescriptor({
            .binding = SET1_BINDING_RANKING_TILE,
            .index = 0,
            .resourceType = RESOURCE_TYPE_TEXTURE,
            .textureView = multiFrameResource.rankingTileTexture->textureView });

        resource.poolDescriptorSet->UpdateDescriptor({
            .binding = SET1_BINDING_VERTEX,
            .index = 0,
            .resourceType = RESOURCE_TYPE_RW_BUFFER,
            .buffer = multiFrameResource.vertexBuffer.buffer});

    }
}

void RenderResourceManager::LoadIcons()
{
    // icons.push_back(std::make_shared<Texture>("Asset/BuildIn/Texture/icon/documentation.png"));
    // icons.push_back(std::make_shared<Texture>("Asset/BuildIn/Texture/icon/world.png"));
    // icons.push_back(std::make_shared<Texture>("Asset/BuildIn/Texture/icon/entity.png"));
    icons.push_back(std::make_shared<Texture>("Asset/BuildIn/Texture/icon/camera.png"));
    icons.push_back(std::make_shared<Texture>("Asset/BuildIn/Texture/icon/directionalLight.png"));
    icons.push_back(std::make_shared<Texture>("Asset/BuildIn/Texture/icon/pointLight.png"));
    // icons.push_back(std::make_shared<Texture>("Asset/BuildIn/Texture/icon/spotLight.png"));
    // icons.push_back(std::make_shared<Texture>("Asset/BuildIn/Texture/icon/skyLight.png"));
    // icons.push_back(std::make_shared<Texture>("Asset/BuildIn/Texture/icon/material.png"));
    // icons.push_back(std::make_shared<Texture>("Asset/BuildIn/Texture/icon/text.png"));
    // icons.push_back(std::make_shared<Texture>("Asset/BuildIn/Texture/icon/decal.png"));
    // icons.push_back(std::make_shared<Texture>("Asset/BuildIn/Texture/icon/postProcessVolume.png"));
    // icons.push_back(std::make_shared<Texture>("Asset/BuildIn/Texture/icon/exponentialHeightFog.png"));
    // icons.push_back(std::make_shared<Texture>("Asset/BuildIn/Texture/icon/volumetricCloud.png"));
    // icons.push_back(std::make_shared<Texture>("Asset/BuildIn/Texture/icon/atmosphericFog.png"));
    // icons.push_back(std::make_shared<Texture>("Asset/BuildIn/Texture/icon/skyAtmosphere.png"));

    // iconInfo.documentationIcon          = icons[0]->textureID;
    // iconInfo.worldIcon                  = icons[1]->textureID;
    // iconInfo.entityIcon                 = icons[2]->textureID;
    iconInfo.cameraIcon                 = icons[0]->textureID;
    iconInfo.directionalLightIcon       = icons[1]->textureID;
    iconInfo.pointLightIcon             = icons[2]->textureID;
    // iconInfo.spotLightIcon              = icons[6]->textureID;
    // iconInfo.skyLightIcon               = icons[7]->textureID;
    // iconInfo.materialIcon               = icons[8]->textureID;
    // iconInfo.textIcon                   = icons[9]->textureID;
    // iconInfo.decalIcon                  = icons[10]->textureID;
    // iconInfo.postProcessVolumeIcon      = icons[11]->textureID;
    // iconInfo.exponentialHeightFogIcon   = icons[12]->textureID;
    // iconInfo.volumetricCloudIcon        = icons[13]->textureID;
    // iconInfo.atmosphericFogIcon         = icons[14]->textureID;
    // iconInfo.skyAtmosphereIcon          = icons[15]->textureID;
}