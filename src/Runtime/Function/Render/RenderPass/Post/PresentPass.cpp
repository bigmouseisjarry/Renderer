#include "PresentPass.h"
#include "Function/Global/EngineContext.h"
#include "Function/Render/RHI/RHICommandList.h"
#include "Function/Render/RHI/RHIStructs.h"
#include "Function/Render/RenderResource/RenderResourceManager.h"

void PresentPass::Init()
{
    auto backend = EngineContext::RHI();

    computeShader = Shader(EngineContext::File()->ShaderPath() + "post_process/present_encode.comp.spv", SHADER_FREQUENCY_COMPUTE);

    RHIRootSignatureInfo rootSignatureInfo = {};
    rootSignatureInfo.AddEntry(EngineContext::RenderResource()->GetSet2RootSignature()->GetInfo());
    rootSignature = backend->CreateRootSignature(rootSignatureInfo);

    RHIComputePipelineInfo pipelineInfo   = {};
    pipelineInfo.rootSignature            = rootSignature;
    pipelineInfo.computeShader            = computeShader.shader;
    computePipeline                       = backend->CreateComputePipeline(pipelineInfo);
}

void PresentPass::Build(RDGBuilder& builder)
{
    RHITextureRef swapchainTexture = EngineContext::Render()->GetSwapchain()->GetTexture(EngineContext::ThreadPool()->ThreadFrameIndex());

    RDGTextureHandle outColor = builder.GetTexture("Final LDR Color");

    Extent2D windowExtent = EngineContext::Render()->GetWindowsExtent();

    // 12-07透光实验刀：present前插入encode收口compute——Final LDR(线性域)→精确sRGB→UNORM8中转，
    // present节点原样blit（UNORM→UNORM数值直通，屏障循环不动）。UI bleed自此获compositor同款encode放大。
    RDGTextureHandle encoded = builder.GetOrCreateTexture("Encoded Present")
        .Exetent({windowExtent.width, windowExtent.height, 1})
        .Format(EngineContext::Render()->GetColorFormat())
        .ArrayLayers(1)
        .MipLevels(1)
        .MemoryUsage(MEMORY_USAGE_GPU_ONLY)
        .AllowReadWrite()
        .Finish();

    RDGComputePassHandle encodePass = builder.CreateComputePass("Present Encode")
        .AddFlag(RDGPassFlags::ForceGraphicsQueue)
        .RootSignature(rootSignature)
        .Shaders({computeShader.shader})
        .Read(2, SET2_BINDING_PRESENT_LINEAR_IN, 0, outColor)
        .ReadWrite(2, SET2_BINDING_PRESENT_ENCODED_OUT, 0, encoded)
        .Execute([this, windowExtent](RDGPassContext context) {   // 12-06两分法：局部按值拷贝（[&]读死栈=0组dispatch黑屏案）
            RHICommandListRef command = context.command;
            command->SetComputePipeline(computePipeline);
            command->BindDescriptorSet(context.descriptors[2], 2);
            command->Dispatch(  Math::CeilDivide(windowExtent.width, 16),
                                Math::CeilDivide(windowExtent.height, 16),
                                1);
        })
        .Finish();

    RDGTextureHandle present = builder.CreateTexture("Present")
        .Import(swapchainTexture)   // 帧首UNDEFINED兜底/记录稳态PREVENT与手工屏障环自洽（pass内PRESENT↔TRANSFER_DST手工循环）
        .Finish();

    RDGPresentPassHandle pass = builder.CreatePresentPass(GetName())
        .PresentTexture(present)
        .Texture(encoded)
        .Finish();
}
