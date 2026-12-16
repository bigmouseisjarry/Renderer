#include "DeferredLightingPass.h"
#include "Function/Global/EngineContext.h"
#include "Function/Render/RHI/RHIStructs.h"
#include <memory>

void DeferredLightingPass::Init()
{
    auto backend = EngineContext::RHI();

    localShader        = Shader(EngineContext::File()->ShaderPath() + "deferred_lighting/deferred_lighting_local.comp.spv", SHADER_FREQUENCY_COMPUTE);
    directionalShader  = Shader(EngineContext::File()->ShaderPath() + "deferred_lighting/deferred_lighting_directional.comp.spv", SHADER_FREQUENCY_COMPUTE);
    sunShader          = Shader(EngineContext::File()->ShaderPath() + "deferred_lighting/deferred_lighting_sun.comp.spv", SHADER_FREQUENCY_COMPUTE);
    compositeShader    = Shader(EngineContext::File()->ShaderPath() + "deferred_lighting/deferred_lighting_composite.comp.spv", SHADER_FREQUENCY_COMPUTE);

    RHIRootSignatureInfo rootSignatureInfo = {};
    rootSignatureInfo.AddEntry(EngineContext::RenderResource()->GetPerFrameRootSignature()->GetInfo())
                     .AddEntry(EngineContext::RenderResource()->GetBindlessRootSignature()->GetInfo())
                     .AddEntry(EngineContext::RenderResource()->GetSet2RootSignature()->GetInfo())
                     .AddPushConstant({sizeof(DeferredLightingSetting), SHADER_FREQUENCY_COMPUTE});
    rootSignature = backend->CreateRootSignature(rootSignatureInfo);

    RHIComputePipelineInfo pipelineInfo     = {};
    pipelineInfo.rootSignature              = rootSignature;

    pipelineInfo.computeShader = localShader.shader;
    localPipeline   = backend->CreateComputePipeline(pipelineInfo);
    pipelineInfo.computeShader = directionalShader.shader;
    directionalPipeline   = backend->CreateComputePipeline(pipelineInfo);
    pipelineInfo.computeShader = sunShader.shader;
    sunPipeline     = backend->CreateComputePipeline(pipelineInfo);
    pipelineInfo.computeShader = compositeShader.shader;
    compositePipeline   = backend->CreateComputePipeline(pipelineInfo);
}

void DeferredLightingPass::Build(RDGBuilder& builder)
{
    Extent2D windowExtent = EngineContext::Render()->GetWindowsExtent();

    RDGTextureHandle diffuse        = builder.GetTexture("G-Buffer Diffuse/Metallic");
    RDGTextureHandle normal         = builder.GetTexture("G-Buffer Normal/Roughness");
    RDGTextureHandle emission       = builder.GetTexture("G-Buffer Emission");
    RDGTextureHandle geometricNormal = builder.GetTexture("G-Buffer Geometric Normal/AO");
    RDGTextureHandle materialParams = builder.GetTexture("G-Buffer Specular F0/Roughness");
    // IOR读边退役（12-08 thin刀）：G-Buffer IOR随GBufferThinPass退役停用，set2槽位声明保留配池布局

    RDGTextureHandle outColor = builder.GetOrCreateTexture("DI Noisy HDR Color")
        .Exetent({windowExtent.width, windowExtent.height, 1})
        .Format(EngineContext::Render()->GetHdrColorFormat())
        .ArrayLayers(1)
        .MipLevels(1)
        .MemoryUsage(MEMORY_USAGE_GPU_ONLY)
        .AllowReadWrite()
        .AllowRenderTarget()
        .Finish();

    // b-1刀：太阳直射SIGMA信号（rgb=不带影直射/a=penumbra噪声影）；sigmaPath=0时无人写无人读=纯占位
    RDGTextureHandle sunDirect = builder.GetOrCreateTexture("Sun Direct Noisy HDR")
        .Exetent({windowExtent.width, windowExtent.height, 1})
        .Format(EngineContext::Render()->GetHdrColorFormat())
        .ArrayLayers(1)
        .MipLevels(1)
        .MemoryUsage(MEMORY_USAGE_GPU_ONLY)
        .AllowReadWrite()
        .AllowRenderTarget()
        .Finish();

    // 变体刀：TRANSLUCENCY变体的IN_TRANSLUCENCY输入（x=lit旗标/yzw=透射色，opaque恒0）
    RDGTextureHandle sunTranslucency = builder.GetOrCreateTexture("Sun Translucency Noisy")
        .Exetent({windowExtent.width, windowExtent.height, 1})
        .Format(FORMAT_R8G8B8A8_UNORM)
        .ArrayLayers(1)
        .MipLevels(1)
        .MemoryUsage(MEMORY_USAGE_GPU_ONLY)
        .AllowReadWrite()
        .Finish();

    if( IsEnabled() &&
        !EngineContext::Render()->IsPassEnabled(RESTIR_DI_PASS) &&
        !EngineContext::Render()->IsPassEnabled(RAY_TRACING_BASE_PASS) &&
        !EngineContext::Render()->IsPassEnabled(PATH_TRACING_PASS))
    {
        // 链式RMW：①local覆盖写(local直接光+emission) → ②方向灯非太阳(条件声明) → ③sun(RMW)
        // 跳过逻辑与单体时代等价：三旗任一启用则全家不声明

        // 局部灯块 //////////////////////////////////////////////////////////////////////
        builder.CreateComputePass(GetName() + " Local")
            .RootSignature(rootSignature)
            .Shaders({localShader.shader})
            .Read(2, SET2_BINDING_HISTORY_DEPTH, 0, builder.GetTexture("Depth"))
            .ReadWrite(2, SET2_BINDING_TILE_LIGHTS, 0, builder.GetBuffer("Tile Lights"))
            // local的RT版照明(SolveDirectLightingPBS→RTShadow→
            // RayQueryVisibility, light.glsl:104间接调用链)真遍历TLAS却漏AS边——旧set1池绑有效句柄时
            // 静默(漏边只乱序)，set2化后没边=没描述符=遍历池化垃圾句柄→GPU挂死(frame3确定性复现)
            .ReadAccelerationStructure(2, SET2_BINDING_TLAS, builder.GetBuffer("TLAS Storage"))
            .Read(2, SET2_BINDING_GBUFFER_DIFFUSE_METALLIC, 0, diffuse)
            .Read(2, SET2_BINDING_GBUFFER_NORMAL_ROUGHNESS, 0, normal)
            .Read(2, SET2_BINDING_GBUFFER_EMISSION, 0, emission)
            .Read(2, SET2_BINDING_GBUFFER_GEOMETRIC_NORMAL_AO, 0, geometricNormal)
            .Read(2, SET2_BINDING_GBUFFER_SPECULAR_F0_ROUGHNESS, 0, materialParams)
            .ReadWrite(2, SET2_BINDING_FINAL_COLOR, 0, outColor)
            .Execute([&](RDGPassContext context) {
                Extent2D extent = EngineContext::Render()->GetWindowsExtent();
                RHICommandListRef command = context.command;
                command->SetComputePipeline(localPipeline);
                command->BindDescriptorSet(EngineContext::RenderResource()->GetPerFrameDescriptorSet(), 0);
                command->BindDescriptorSet(EngineContext::RenderResource()->GetPoolDescriptorSet(), 1);
                command->BindDescriptorSet(context.descriptors[2], 2);
                command->PushConstants(&setting, sizeof(DeferredLightingSetting), SHADER_FREQUENCY_COMPUTE);
                command->Dispatch(Math::CeilDivide(extent.width, 16), Math::CeilDivide(extent.height, 16), 1);
            })
            .Finish();

        // 阶段② 方向灯块非太阳 ////////////////////////////////////////////////////////////////
        // 现状唯一方向灯=太阳（sunSlot=0）由阶段③负责，本段恒不声明；
        // 非太阳方向灯随多方向光刀启用（directionalPipeline已在此养着）

        // 阶段③ 太阳 //////////////////////////////////////////////////////////////////////////
        auto dirLight = EngineContext::Render()->GetLightManager()->GetDirectionalLight();
        bool hasSun = dirLight && dirLight->Enable();
        if(hasSun)
        {
            builder.CreateComputePass(GetName() + " Sun")
                .RootSignature(rootSignature)
                .Shaders({sunShader.shader})
                .Read(2, SET2_BINDING_HISTORY_DEPTH, 0, builder.GetTexture("Depth"))
                .Read(2, SET2_BINDING_GBUFFER_DIFFUSE_METALLIC, 0, diffuse)
                .Read(2, SET2_BINDING_GBUFFER_NORMAL_ROUGHNESS, 0, normal)
                .Read(2, SET2_BINDING_GBUFFER_EMISSION, 0, emission)
                .Read(2, SET2_BINDING_GBUFFER_GEOMETRIC_NORMAL_AO, 0, geometricNormal)
                .Read(2, SET2_BINDING_GBUFFER_SPECULAR_F0_ROUGHNESS, 0, materialParams)
                .ReadWrite(2, SET2_BINDING_FINAL_COLOR, 0, outColor)
                .ReadWrite(2, SET2_BINDING_SUN_DIRECT_COLOR, 0, sunDirect)
                .ReadWrite(2, SET2_BINDING_SUN_TRANSLUCENCY, 0, sunTranslucency)   // 变体刀：lit旗标
                // sun阴影经RayQueryCore遍历TLAS(deferred_lighting_sun.comp:82)
                // 却漏声明AS读边→异步compute队列与图形队列的TLAS BUILD并发(frame200实证q1b5 wait v6965<TLAS批signal v6969)
                .ReadAccelerationStructure(2, SET2_BINDING_TLAS, builder.GetBuffer("TLAS Storage"))
                .Execute([&](RDGPassContext context) {
                    Extent2D extent = EngineContext::Render()->GetWindowsExtent();
                    RHICommandListRef command = context.command;
                    command->SetComputePipeline(sunPipeline);
                    command->BindDescriptorSet(EngineContext::RenderResource()->GetPerFrameDescriptorSet(), 0);
                    command->BindDescriptorSet(EngineContext::RenderResource()->GetPoolDescriptorSet(), 1);
                    command->BindDescriptorSet(context.descriptors[2], 2);
                    command->PushConstants(&setting, sizeof(DeferredLightingSetting), SHADER_FREQUENCY_COMPUTE);
                    command->Dispatch(Math::CeilDivide(extent.width, 16), Math::CeilDivide(extent.height, 16), 1);
                })
                .Finish();
        }

        // Debug /////////////////////////////////////////////////////////////////////
        auto compositePass = builder.CreateComputePass(GetName() + " Debug")
            .RootSignature(rootSignature)
            .Shaders({compositeShader.shader})
            .Read(2, SET2_BINDING_HISTORY_DEPTH, 0, builder.GetTexture("Depth"))
            .Read(2, SET2_BINDING_GBUFFER_DIFFUSE_METALLIC, 0, diffuse)
            .Read(2, SET2_BINDING_GBUFFER_NORMAL_ROUGHNESS, 0, normal)
            .Read(2, SET2_BINDING_GBUFFER_EMISSION, 0, emission)
            .Read(2, SET2_BINDING_GBUFFER_GEOMETRIC_NORMAL_AO, 0, geometricNormal)
            .Read(2, SET2_BINDING_GBUFFER_SPECULAR_F0_ROUGHNESS, 0, materialParams)
            .ReadWrite(2, SET2_BINDING_FINAL_COLOR, 0, outColor)
            .Execute([&](RDGPassContext context) {
                Extent2D extent = EngineContext::Render()->GetWindowsExtent();
                RHICommandListRef command = context.command;
                command->SetComputePipeline(compositePipeline);
                command->BindDescriptorSet(EngineContext::RenderResource()->GetPerFrameDescriptorSet(), 0);
                command->BindDescriptorSet(EngineContext::RenderResource()->GetPoolDescriptorSet(), 1);
                command->BindDescriptorSet(context.descriptors[2], 2);
                command->PushConstants(&setting, sizeof(DeferredLightingSetting), SHADER_FREQUENCY_COMPUTE);
                command->Dispatch(Math::CeilDivide(extent.width, 16), Math::CeilDivide(extent.height, 16), 1);
            })
            .Finish();
    }
}
