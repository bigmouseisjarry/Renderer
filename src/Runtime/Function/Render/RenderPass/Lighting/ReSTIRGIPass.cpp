#include "ReSTIRGIPass.h"
#include "Core/Math/Math.h"
#include "Function/Global/EngineContext.h"
#include "Function/Render/RDG/RDGHandle.h"
#include "Function/Render/RHI/RHIStructs.h"
#include "Function/Render/RenderPass/RenderPass.h"
#include <cstdint>

#define NUM_NEIGHBORS 1

void ReSTIRGIPass::Init()
{
    auto backend = EngineContext::RHI();

    computeShader[0] = Shader(EngineContext::File()->ShaderPath() + "restir_gi/temporal_reuse.comp.spv", SHADER_FREQUENCY_COMPUTE);
    computeShader[1] = Shader(EngineContext::File()->ShaderPath() + "restir_gi/spatial_reuse.comp.spv", SHADER_FREQUENCY_COMPUTE);
    computeShader[2] = Shader(EngineContext::File()->ShaderPath() + "restir_gi/lighting.comp.spv", SHADER_FREQUENCY_COMPUTE);

    RHIRootSignatureInfo rootSignatureInfo = {};
    rootSignatureInfo.AddEntry(EngineContext::RenderResource()->GetPerFrameRootSignature()->GetInfo())
                     .AddEntry(EngineContext::RenderResource()->GetBindlessRootSignature()->GetInfo())
                     .AddEntry(EngineContext::RenderResource()->GetSet2RootSignature()->GetInfo());      
    rootSignature = backend->CreateRootSignature(rootSignatureInfo);

    RHIComputePipelineInfo compPipelineInfo     = {};
    compPipelineInfo.rootSignature              = rootSignature;

    compPipelineInfo.computeShader              = computeShader[0].shader;
    computePipeline[0] = backend->CreateComputePipeline(compPipelineInfo);

    compPipelineInfo.computeShader              = computeShader[1].shader;
    computePipeline[1] = backend->CreateComputePipeline(compPipelineInfo);

    compPipelineInfo.computeShader              = computeShader[2].shader;
    computePipeline[2] = backend->CreateComputePipeline(compPipelineInfo);
}

void ReSTIRGIPass::Build(RDGBuilder& builder)
{
    if( IsEnabled() &&
        !EngineContext::Render()->IsPassEnabled(PATH_TRACING_PASS))
    {
        Extent2D windowExtent = EngineContext::Render()->GetWindowsExtent();

        RDGTextureHandle diffuse         = builder.GetTexture("G-Buffer Diffuse/Metallic");
        RDGTextureHandle normal          = builder.GetTexture("G-Buffer Normal/Roughness");
        RDGTextureHandle emission        = builder.GetTexture("G-Buffer Emission");
        RDGTextureHandle specularF0      = builder.GetTexture("G-Buffer Specular F0/Roughness");
        RDGTextureHandle geometricNormal = builder.GetTexture("G-Buffer Geometric Normal/AO");   
        RDGTextureHandle reprojectionOut = builder.GetTexture("Reprojection Out");

        RDGTextureHandle restirDiffuseColor = builder.GetOrCreateTexture("GI Diffuse Noisy HDR") 
            .Exetent({windowExtent.width, windowExtent.height, 1})
            .Format(EngineContext::Render()->GetHdrColorFormat())
            .ArrayLayers(1)
            .MipLevels(1)
            .MemoryUsage(MEMORY_USAGE_GPU_ONLY)
            .AllowReadWrite()
            .AllowRenderTarget()
            .Finish(); 

        RDGTextureHandle restirSpecularColor = builder.GetOrCreateTexture("GI Specular Noisy HDR") 
            .Exetent({windowExtent.width, windowExtent.height, 1})
            .Format(EngineContext::Render()->GetHdrColorFormat())
            .ArrayLayers(1)
            .MipLevels(1)
            .MemoryUsage(MEMORY_USAGE_GPU_ONLY)
            .AllowReadWrite()
            .AllowRenderTarget()
            .Finish();

        RDGBufferHandle resBuffer0 = builder.CreateBuffer("Reservoir Buffer 0")
            .Import(reservoirsBuffer[0].buffer, RESOURCE_STATE_UNORDERED_ACCESS)
            .Finish();

        RDGBufferHandle resBuffer1 = builder.CreateBuffer("Reservoir Buffer 1")
            .Import(reservoirsBuffer[1].buffer, RESOURCE_STATE_UNORDERED_ACCESS)
            .Finish();

        RDGBufferHandle settingBuf = builder.GetOrCreateBuffer(GetName() + " Setting")
            .Import(restirSettingBuffer.buffer, RESOURCE_STATE_UNORDERED_ACCESS)
            .Finish();

        RDGBufferHandle prevReservoir   = resBuffer0;     // temporal 的上帧输入
        RDGBufferHandle resultReservoir = resBuffer0;     // spatial 输出 = lighting 输入 = 下帧的上帧

        setting.combineMode = EngineContext::Render()->IsPassEnabled(RESTIR_DI_PASS) ? 2 : 1;
        restirSettingBuffer.SetData(setting);

        RDGComputePassHandle pass0 = builder.CreateComputePass(GetName() + " Temporal Reuse")
            .RootSignature(rootSignature)
            .Shaders({computeShader[0].shader})
            .Read(2, SET2_BINDING_GBUFFER_NORMAL_ROUGHNESS, 0, normal)
            .Read(2, SET2_BINDING_HISTORY_DEPTH, 0, builder.GetTexture("Depth"))
            .Read(2, SET2_BINDING_HISTORY_DEPTH, 1, builder.GetTexture("Previous Depth"), VIEW_TYPE_2D, {})
            .ReadWrite(2, SET2_BINDING_RESTIR_GI_RESERVOIRS, 0, resBuffer1)
            .ReadWrite(2, SET2_BINDING_RESTIR_GI_PREV_RESERVOIRS, 0, prevReservoir)
            .Read(2, SET2_BINDING_REPROJECTION_RESULT, 0, reprojectionOut)
            .ReadWrite(2, SET2_BINDING_RESTIR_GI_SETTING, 0, settingBuf)
            // temporal/spatial的lighting评估经light.glsl读TILE_LIGHTS(b102)，
            // 灯布局重构时只给Cluster/Deferred/Fog补了边——本pass漏声明→槽装池化陈货→GPU-AV实证
            // null/OOB读。与DeferredLightingPass:90同款ReadWrite惯例
            .ReadWrite(2, SET2_BINDING_TILE_LIGHTS, 0, builder.GetBuffer("Tile Lights"))
            // temporal的可见性复用/初始p̂ray(temporal_reuse.comp:80,99
            // RayQueryVisibility/RayTraceHitRadiance)遍历TLAS却漏声明AS读边→异步compute与图形队列的
            // TLAS BUILD并发读半建节点(frame200实证q1b5 wait v6965<TLAS批signal v6969)——同槽必死/
            // 对端槽零死的全部死亡约束由此闭合
            .ReadAccelerationStructure(2, SET2_BINDING_TLAS, builder.GetBuffer("TLAS Storage"))
            // temporal的RayTraceHitRadiance→RayQueryHitSurface解页（NANITE_PAGES命中属性/表2票据材质
            // ——刀5：FetchMaterialID退役，命中材质=A行表1票→col1 cell→配方；spatial走Visibility不解包故无此边）
            .Read(2, SET2_BINDING_NANITE_PAGES, 0, builder.GetBuffer("Nanite Pages"))
            .Read(2, SET2_BINDING_BIN_VERDICT_TABLE, 0, builder.GetBuffer("Bin Verdict Table"))
            .Read(2, SET2_BINDING_BIN_RECIPE_TABLE, 0, builder.GetBuffer("Bin Recipe Table"))
            .Execute([&](RDGPassContext context) {

                RHICommandListRef command = context.command;
                command->SetComputePipeline(computePipeline[0]);
                command->BindDescriptorSet(EngineContext::RenderResource()->GetPerFrameDescriptorSet(), 0);
                command->BindDescriptorSet(EngineContext::RenderResource()->GetPoolDescriptorSet(), 1);  
                command->BindDescriptorSet(context.descriptors[2], 2);
                command->Dispatch(  Math::CeilDivide(EngineContext::Render()->GetWindowsExtent().width, 16),     
                                    Math::CeilDivide(EngineContext::Render()->GetWindowsExtent().height, 16), 
                                    1);
            })
            .Finish();

        RDGComputePassHandle pass1 = builder.CreateComputePass(GetName() + " Spatial Reuse")
            .RootSignature(rootSignature)
            .Shaders({computeShader[1].shader})
            .Read(2, SET2_BINDING_HISTORY_DEPTH, 0, builder.GetTexture("Depth"))
            .Read(2, SET2_BINDING_GBUFFER_NORMAL_ROUGHNESS, 0, normal)
            .ReadWrite(2, SET2_BINDING_RESTIR_GI_SETTING, 0, settingBuf)
            .ReadWrite(2, SET2_BINDING_RESTIR_GI_RESERVOIRS, 0, resBuffer1)
            .ReadWrite(2, SET2_BINDING_RESTIR_GI_RESULT_RESERVOIRS, 0, resultReservoir)
            .ReadAccelerationStructure(2, SET2_BINDING_TLAS, builder.GetBuffer("TLAS Storage"))
            .Execute([&](RDGPassContext context) {

                RHICommandListRef command = context.command;
                command->SetComputePipeline(computePipeline[1]);
                command->BindDescriptorSet(EngineContext::RenderResource()->GetPerFrameDescriptorSet(), 0);
                command->BindDescriptorSet(EngineContext::RenderResource()->GetPoolDescriptorSet(), 1);  
                command->BindDescriptorSet(context.descriptors[2], 2);
                command->Dispatch(  Math::CeilDivide(EngineContext::Render()->GetWindowsExtent().width, 16),     
                                    Math::CeilDivide(EngineContext::Render()->GetWindowsExtent().height, 16), 
                                    1);
            })
            .Finish();

        RDGComputePassHandle pass2 = builder.CreateComputePass(GetName() + " Lighting")
            .RootSignature(rootSignature)
            .Shaders({computeShader[2].shader})
            .Read(2, SET2_BINDING_GBUFFER_DIFFUSE_METALLIC, 0, diffuse)
            .Read(2, SET2_BINDING_GBUFFER_NORMAL_ROUGHNESS, 0, normal)
            .Read(2, SET2_BINDING_GBUFFER_EMISSION, 0, emission)
            .Read(2, SET2_BINDING_GBUFFER_SPECULAR_F0_ROUGHNESS, 0, specularF0)
            .Read(2, SET2_BINDING_GBUFFER_GEOMETRIC_NORMAL_AO, 0, geometricNormal)
            .ReadWrite(2, SET2_BINDING_RESTIR_GI_SETTING, 0, settingBuf)
            .ReadWrite(2, SET2_BINDING_RESTIR_GI_RESULT_RESERVOIRS, 0, resultReservoir)
            .Read(2, SET2_BINDING_HISTORY_DEPTH, 0, builder.GetTexture("Depth"))
            .Read(2, SET2_BINDING_HISTORY_DEPTH, 1, builder.GetTexture("Previous Depth"), VIEW_TYPE_2D, {})
            .ReadWrite(2, SET2_BINDING_GI_DIFFUSE_COLOR, 0, restirDiffuseColor)
            .Execute([&](RDGPassContext context) {       

                RHICommandListRef command = context.command; 
                command->SetComputePipeline(computePipeline[2]);
                command->BindDescriptorSet(EngineContext::RenderResource()->GetPerFrameDescriptorSet(), 0);
                command->BindDescriptorSet(EngineContext::RenderResource()->GetPoolDescriptorSet(), 1);
                command->BindDescriptorSet(context.descriptors[2], 2);
                command->Dispatch(  Math::CeilDivide(EngineContext::Render()->GetWindowsExtent().width, 16), 
                                    Math::CeilDivide(EngineContext::Render()->GetWindowsExtent().height, 16), 
                                    1);
            })
            .Finish();
    }
}

