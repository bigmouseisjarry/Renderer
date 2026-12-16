#include "PostProcessingPass.h"
#include "Function/Render/RenderPass/FrameDump.h"
#include "Function/Global/EngineContext.h"
#include "Function/Render/RDG/RDGHandle.h"
#include "Function/Render/RHI/RHIStructs.h"
#include <cstdint>

void PostProcessingPass::Init()
{
    auto backend = EngineContext::RHI();

    computeShader = Shader(EngineContext::File()->ShaderPath() + "post_process/post_process.comp.spv", SHADER_FREQUENCY_COMPUTE);

    RHIRootSignatureInfo rootSignatureInfo = {};
    rootSignatureInfo.AddEntry(EngineContext::RenderResource()->GetSet2RootSignature()->GetInfo())       
                     .AddPushConstant({sizeof(PostProcessingSetting), SHADER_FREQUENCY_COMPUTE});
    rootSignature = backend->CreateRootSignature(rootSignatureInfo);

    RHIComputePipelineInfo pipelineInfo     = {};
    pipelineInfo.rootSignature              = rootSignature;
    pipelineInfo.computeShader              = computeShader.shader; 
    computePipeline   = backend->CreateComputePipeline(pipelineInfo);
}   

void PostProcessingPass::Build(RDGBuilder& builder) 
{

    setting.enable = IsEnabled() ? 1.0f : 0.0;

    Extent2D windowExtent = EngineContext::Render()->GetWindowsExtent();

    RDGTextureHandle stableColor = builder.GetTexture("Stable HDR Color");

    RDGBufferHandle exposureData = builder.GetBuffer("Exposure Data");

    RDGTextureHandle outColor = builder.GetOrCreateTexture("Final LDR Color")
        .Exetent({windowExtent.width, windowExtent.height, 1})
        .Format(EngineContext::Render()->GetHdrColorFormat())   // 12-07手术：16F线性域=shader写decode(T)（NRD FP16形态）——present_encode收口encode后屏上=encode(decode(T))=T复原；UI混合获compositor同款bleed放大
        .ArrayLayers(1)
        .MipLevels(1)
        .MemoryUsage(MEMORY_USAGE_GPU_ONLY)
        .AllowReadWrite()
        .AllowRenderTarget()
        .Finish();

    RDGComputePassHandle pass = builder.CreateComputePass(GetName())
        .AddFlag(RDGPassFlags::ForceGraphicsQueue)
        .RootSignature(rootSignature)
        .Shaders({computeShader.shader})             
        .Read(2, SET2_BINDING_IN_COLOR, 0, stableColor)
        .ReadWrite(2, SET2_BINDING_POSTPROCESS_OUT, 0, outColor)
        .ReadWrite(2, SET2_BINDING_EXPOSURE_DATA, 0, exposureData)
        .Execute([&](RDGPassContext context) {       

            RHICommandListRef command = context.command; 
            command->SetComputePipeline(computePipeline);
            command->BindDescriptorSet(context.descriptors[2], 2);
            command->PushConstants(&setting, sizeof(PostProcessingSetting), SHADER_FREQUENCY_COMPUTE);
            command->Dispatch(  Math::CeilDivide(EngineContext::Render()->GetWindowsExtent().width, 16), 
                                Math::CeilDivide(EngineContext::Render()->GetWindowsExtent().height, 16), 
                                1);
        })
        .Finish();

    // Final LDR产出后、Gizmo/UI合成前，逐帧拷入大staging
    //（RDG拷贝pass，帧内CPU零开销；帧号/槽号由FrameDump入册，窗口收满后MainLoop落盘退出）
    if(FrameDump::Enabled())
    {
        uint32_t dumpOffset = 0;
        uint32_t dumpBytes = 0;
        RHIBufferRef dumpStaging = FrameDump::PrepareRegion(dumpOffset, dumpBytes);
        if(dumpStaging != nullptr)
        {
            RDGBufferHandle dumpNode = builder.GetOrCreateBuffer("Frame Dump Staging")
                .Import(dumpStaging, RESOURCE_STATE_UNDEFINED)
                .Finish();

            builder.CreateCopyPass("Frame Dump Copy")
                .AddFlag(RDGPassFlags::ForceGraphicsQueue)
                .From(outColor, {TEXTURE_ASPECT_COLOR, 0, 0, 1})
                .To(dumpNode, dumpOffset, dumpBytes)
                .Finish();
        }
    }

    // SC card readback copy已随SC退役
}
