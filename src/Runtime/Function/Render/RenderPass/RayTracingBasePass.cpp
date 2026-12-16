#include "RayTracingBasePass.h"
#include "Function/Global/EngineContext.h"
#include "Function/Render/RDG/RDGHandle.h"
#include "Function/Render/RHI/RHIStructs.h"
#include <cstdint>

void RayTracingBasePass::Init()
{
    auto backend = EngineContext::RHI();

    rayGenShader     = Shader(EngineContext::File()->ShaderPath() + "ray_tracing/raygen.rgen.spv", SHADER_FREQUENCY_RAY_GEN);
    rayMissShader    = Shader(EngineContext::File()->ShaderPath() + "ray_tracing/miss.rmiss.spv", SHADER_FREQUENCY_RAY_MISS);
    closestHitShader = Shader(EngineContext::File()->ShaderPath() + "ray_tracing/closesthit.rchit.spv", SHADER_FREQUENCY_CLOSEST_HIT);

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
                     .AddEntry(EngineContext::RenderResource()->GetSet2RootSignature()->GetInfo())
                     .AddPushConstant({sizeof(RayTracingBaseSetting), SHADER_FREQUENCY_RAY_TRACING});
    rootSignature = backend->CreateRootSignature(rootSignatureInfo);

    RHIRayTracingPipelineInfo pipelineInfo  = {};
    pipelineInfo.rootSignature              = rootSignature;
    pipelineInfo.shaderBindingTable         = sbt;
    rayTracingPipeline   = backend->CreateRayTracingPipeline(pipelineInfo);
    rayTraceManager->RegisterRayTracingPipeline(rayTracingPipeline);
}   

void RayTracingBasePass::Build(RDGBuilder& builder) 
{
    if(IsEnabled())
    {
        RDGTextureHandle outColor = builder.GetTexture("Noisy HDR Color");

        RDGRayTracingPassHandle pass = builder.CreateRayTracingPass(GetName())
            .RootSignature(rootSignature)
            .Shaders({rayGenShader.shader, rayMissShader.shader, closestHitShader.shader})   
            // 原MESH_CARD_READBACK写戳+5张atlas读边——本pass保留为RT调试视口参考（mode0-4），考古见1daa5b3
            .ReadAccelerationStructure(2, SET2_BINDING_TLAS, builder.GetBuffer("TLAS Storage"))      // 依赖TLAS Update的产出（虚拟边，不绑定描述符；RT读AS）
            .ReadWrite(2, SET2_BINDING_RTB_A, 0, outColor)
            .Execute([&](RDGPassContext context) {       

                RHICommandListRef command = context.command; 
                command->SetRayTracingPipeline(rayTracingPipeline);
                command->BindDescriptorSet(EngineContext::RenderResource()->GetPerFrameDescriptorSet(), 0);
                command->BindDescriptorSet(EngineContext::RenderResource()->GetPoolDescriptorSet(), 1);  
                command->BindDescriptorSet(context.descriptors[2], 2);
                command->PushConstants(&setting, sizeof(RayTracingBaseSetting), SHADER_FREQUENCY_RAY_TRACING);
                command->TraceRays(  EngineContext::Render()->GetWindowsExtent().width, 
                                    EngineContext::Render()->GetWindowsExtent().height, 
                                    1);
            })
            .Finish();
    }
}
