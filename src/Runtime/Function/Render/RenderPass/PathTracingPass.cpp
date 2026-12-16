#include "PathTracingPass.h"
#include "Function/Global/EngineContext.h"
#include "Function/Render/RDG/RDGHandle.h"
#include "Function/Render/RHI/RHIStructs.h"
#include <cstdint>

void PathTracingPass::Init()
{
    auto backend = EngineContext::RHI();

    rayGenShader     = Shader(EngineContext::File()->ShaderPath() + "path_tracing/raygen.rgen.spv", SHADER_FREQUENCY_RAY_GEN);
    rayMissShader    = Shader(EngineContext::File()->ShaderPath() + "path_tracing/miss.rmiss.spv", SHADER_FREQUENCY_RAY_MISS);
    closestHitShader = Shader(EngineContext::File()->ShaderPath() + "path_tracing/closesthit.rchit.spv", SHADER_FREQUENCY_CLOSEST_HIT);

    RHIShaderBindingTableInfo sbtInfo = {};
    sbtInfo.AddRayGenGroup(rayGenShader.shader);
    sbtInfo.AddHitGroup(closestHitShader.shader, nullptr, nullptr);
    sbtInfo.AddMissGroup(rayMissShader.shader);
    // v2SBT hit区铺record（容量+payload来自RT域manager），管线创建后注册回manager收payload喂数
    auto rayTraceManager = EngineContext::Render()->GetRayTraceManager();
    sbtInfo.hitRecordCount       = rayTraceManager->GetRTRecordCapacity();
    sbtInfo.hitRecordPayloadSize = sizeof(RTRecordRow);
    RHIShaderBindingTableRef sbt = EngineContext::RHI()->CreateShaderBindingTable(sbtInfo);

    RHIRootSignatureInfo rootSignatureInfo = {};
    rootSignatureInfo.AddEntry(EngineContext::RenderResource()->GetPerFrameRootSignature()->GetInfo())
                     .AddEntry(EngineContext::RenderResource()->GetBindlessRootSignature()->GetInfo())
                     .AddEntry(EngineContext::RenderResource()->GetSet2RootSignature()->GetInfo())       //
                     .AddPushConstant({sizeof(PathTracingSetting), SHADER_FREQUENCY_RAY_TRACING});
    rootSignature = backend->CreateRootSignature(rootSignatureInfo);

    RHIRayTracingPipelineInfo pipelineInfo  = {};
    pipelineInfo.rootSignature              = rootSignature;
    pipelineInfo.shaderBindingTable         = sbt;
    rayTracingPipeline   = backend->CreateRayTracingPipeline(pipelineInfo);
    rayTraceManager->RegisterRayTracingPipeline(rayTracingPipeline);

    Extent2D extent = EngineContext::Render()->GetWindowsExtent();
    historyColorTex = EngineContext::RHI()->CreateTexture({
        .format = FORMAT_R32G32B32A32_SFLOAT,
        .extent = {extent.width, extent.height, 1},
        .arrayLayers = 1,
        .mipLevels = 1,
        .memoryUsage = MEMORY_USAGE_GPU_ONLY,
        .type = RESOURCE_TYPE_RW_TEXTURE | RESOURCE_TYPE_TEXTURE
    });
}   

void PathTracingPass::Build(RDGBuilder& builder) 
{
    if(IsEnabled())
    {
        RDGTextureHandle outColor = builder.GetTexture("Noisy HDR Color");

        // 稳态=UAV：唯一触碰者是TraceRays的ReadWrite（本pass当前禁用）
        RDGTextureHandle historyColor = builder .CreateTexture("Path Tracing History Color")
            .Import(historyColorTex)
            .Finish();

        RDGRayTracingPassHandle pass = builder.CreateRayTracingPass(GetName())
        .RootSignature(rootSignature)
        .Shaders({rayGenShader.shader, rayMissShader.shader, closestHitShader.shader})   
        .ReadAccelerationStructure(2, SET2_BINDING_TLAS, builder.GetBuffer("TLAS Storage"))
        .ReadWrite(2, SET2_BINDING_PT_A, 0, outColor)
        .ReadWrite(2, SET2_BINDING_PT_B, 0, historyColor)
        .Execute([&](RDGPassContext context) {       

            auto camera = EngineContext::World()->GetActiveScene()->GetActiveCamera();
            if( camera->IsMoved() || 
                EngineContext::Input()->IsKeyPressed(SDL_SCANCODE_R)) 
                setting.totalNumSamples = 0;  // 相机移动后/手动更新后重新累计
            setting.totalNumSamples += setting.numSamples;

            RHICommandListRef command = context.command; 
            command->SetRayTracingPipeline(rayTracingPipeline);
            command->BindDescriptorSet(EngineContext::RenderResource()->GetPerFrameDescriptorSet(), 0);
                command->BindDescriptorSet(EngineContext::RenderResource()->GetPoolDescriptorSet(), 1);  
            command->BindDescriptorSet(context.descriptors[2], 2);
            command->PushConstants(&setting, sizeof(PathTracingSetting), SHADER_FREQUENCY_RAY_TRACING);
            command->TraceRays(  EngineContext::Render()->GetWindowsExtent().width, 
                                EngineContext::Render()->GetWindowsExtent().height, 
                                1);
        })
        .Finish();
    }
}
