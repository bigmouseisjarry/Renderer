#include "NRDPass.h"
#include "Core/Math/Math.h"
#include "Function/Global/Definations.h"
#include "Function/Global/EngineContext.h"
#include "Function/Render/RDG/RDGHandle.h"
#include "Function/Render/RDG/RDGNode.h"
#include "Function/Render/RHI/RHIStructs.h"
#include "Function/Render/RenderPass/RenderPass.h"
#include "NRDDescs.h"
#include "NRDSettings.h"
#include <cstdint>
#include <cstring>

void NRDPass::Init()
{
    Extent2D windowExtent = EngineContext::Render()->GetWindowsExtent();
    auto backend = EngineContext::RHI();

    const nrd::DenoiserDesc specDenoiserDescs[] =
    {
        { 0, nrd::Denoiser::RELAX_SPECULAR },
    };
    const nrd::DenoiserDesc diffDenoiserDescs[] =
    {
        { 0, nrd::Denoiser::REBLUR_DIFFUSE },
    };

    nrd::InstanceCreationDesc specInstanceDesc = {};
    specInstanceDesc.denoisers = specDenoiserDescs;
    specInstanceDesc.denoisersNum = 1;

    nrd::InstanceCreationDesc diffInstanceDesc = {};
    diffInstanceDesc.denoisers = diffDenoiserDescs;
    diffInstanceDesc.denoisersNum = 1;

    NRDIntegrationCreationDesc nrdIntegrationDesc = {};
    nrdIntegrationDesc.queuedFrameNum = FRAMES_IN_FLIGHT;      // i.e. number of frames "in-flight"
    nrdIntegrationDesc.resourceWidth = windowExtent.width;
    nrdIntegrationDesc.resourceHeight = windowExtent.height;
    nrdIntegrationDesc.demoteFloat32to16 = false;

    NRDIntegrationCreationDesc specIntegrationDesc = nrdIntegrationDesc;
    strcpy(specIntegrationDesc.name, "NRD Spec");
    specIntegrationDesc.forceGraphicsQueue = true;             // spec链跟SSSR走graphics队列
    integrationSpec.Recreate(specIntegrationDesc, specInstanceDesc);

    NRDIntegrationCreationDesc diffIntegrationDesc = nrdIntegrationDesc;
    strcpy(diffIntegrationDesc.name, "NRD Diff");
    integrationDiff.Recreate(diffIntegrationDesc, diffInstanceDesc);

    const nrd::DenoiserDesc shadowDenoiserDescs[] =
    {
        { 0, nrd::Denoiser::SIGMA_SHADOW_TRANSLUCENCY },   // 变体刀（11-12）：对齐官方（lit旗标独立通道+原生背光剔除）
    };
    nrd::InstanceCreationDesc shadowInstanceDesc = {};
    shadowInstanceDesc.denoisers = shadowDenoiserDescs;
    shadowInstanceDesc.denoisersNum = 1;

    NRDIntegrationCreationDesc shadowIntegrationDesc = nrdIntegrationDesc;
    strcpy(shadowIntegrationDesc.name, "NRD Shadow");
    integrationShadow.Recreate(shadowIntegrationDesc, shadowInstanceDesc);

    // 持久刀（11-12）：SIGMA的时域记忆途经OUT纹理过夜（帧N的TS输出=帧N+1的Copy输入，
    // Sigma_ShadowTranslucency.hpp:77-81）。RDG transient池按帧索引分桶（RDGPool.h:124，
    // FRAMES_IN_FLIGHT=2）→ 每帧CreateTexture拿到的物理内存轮换，帧N内容流不到帧N+1
    // → history恒为2帧陈货+MV按1帧对齐=系统性错位一帧运动量（"影子跟着走/钉死"根因，
    // 官方Texture::Shadow为一次性持久纹理无此问题）。故Init一次创建+Build每帧Import。
    // （首帧UNDEFINED兜底=垃圾history，TS的disocclusion校验自然拒绝，1-2帧自愈）
    sunShadowTexture = EngineContext::RHI()->CreateTexture({
        .format = FORMAT_R8G8B8A8_UNORM,
        .extent = {windowExtent.width, windowExtent.height, 1},
        .arrayLayers = 1,
        .mipLevels = 1,
        .memoryUsage = MEMORY_USAGE_GPU_ONLY,
        .type = RESOURCE_TYPE_RW_TEXTURE | RESOURCE_TYPE_TEXTURE
    });


    computeShader[0] = Shader(EngineContext::File()->ShaderPath() + "nrd/view_z.comp.spv", SHADER_FREQUENCY_COMPUTE);
    computeShader[1] = Shader(EngineContext::File()->ShaderPath() + "nrd/gi_merge.comp.spv", SHADER_FREQUENCY_COMPUTE);
    computeShader[2] = Shader(EngineContext::File()->ShaderPath() + "nrd/copy_sssr.comp.spv", SHADER_FREQUENCY_COMPUTE);

    {
        RHIRootSignatureInfo viewZRootSignatureInfo = {};
        viewZRootSignatureInfo.AddEntry(EngineContext::RenderResource()->GetPerFrameRootSignature()->GetInfo())
                              .AddEntry(EngineContext::RenderResource()->GetBindlessRootSignature()->GetInfo())
                              .AddEntry(EngineContext::RenderResource()->GetSet2RootSignature()->GetInfo())       
                              .AddPushConstant({sizeof(setting), SHADER_FREQUENCY_COMPUTE});
                                                                 

        viewZRootSignature = backend->CreateRootSignature(viewZRootSignatureInfo);

        RHIComputePipelineInfo pipelineInfo = {};
        pipelineInfo.rootSignature = viewZRootSignature;
        pipelineInfo.computeShader = computeShader[0].shader;
        computePipeline[0] = backend->CreateComputePipeline(pipelineInfo);
    }


    {
        RHIRootSignatureInfo combineRootSignatureInfo = {};
        combineRootSignatureInfo.AddEntry(EngineContext::RenderResource()->GetPerFrameRootSignature()->GetInfo())
                     .AddEntry(EngineContext::RenderResource()->GetBindlessRootSignature()->GetInfo())
            .AddEntry(EngineContext::RenderResource()->GetSet2RootSignature()->GetInfo())       
            .AddPushConstant({sizeof(mergeSetting), SHADER_FREQUENCY_COMPUTE});  

        combineRootSignature = backend->CreateRootSignature(combineRootSignatureInfo);

        RHIComputePipelineInfo pipelineInfo = {};
        pipelineInfo.rootSignature = combineRootSignature;
        pipelineInfo.computeShader = computeShader[1].shader;
        computePipeline[1] = backend->CreateComputePipeline(pipelineInfo);
    }

    {
        RHIRootSignatureInfo copySssrRootSignatureInfo = {};
        copySssrRootSignatureInfo.AddEntry(EngineContext::RenderResource()->GetPerFrameRootSignature()->GetInfo())
                     .AddEntry(EngineContext::RenderResource()->GetBindlessRootSignature()->GetInfo())
                     .AddEntry(EngineContext::RenderResource()->GetSet2RootSignature()->GetInfo())       
                     .AddPushConstant({sizeof(setting), SHADER_FREQUENCY_COMPUTE});

        copySssrRootSignature = backend->CreateRootSignature(copySssrRootSignatureInfo);

        RHIComputePipelineInfo pipelineInfo = {};
        pipelineInfo.rootSignature = copySssrRootSignature;
        pipelineInfo.computeShader = computeShader[2].shader;
        computePipeline[2] = backend->CreateComputePipeline(pipelineInfo);
    }

    // confidenceTexture = EngineContext::RHI()->CreateTexture({
    //     .format = FORMAT_R16_SFLOAT,
    //     .extent = {windowExtent.width, windowExtent.height, 1},
    //     .arrayLayers = 1,
    //     .mipLevels = 1,
    //     .memoryUsage = MEMORY_USAGE_GPU_ONLY,
    //     .type = RESOURCE_TYPE_RW_TEXTURE | RESOURCE_TYPE_TEXTURE
    // });
}   

void NRDPass::Build(RDGBuilder& builder) 
{
    bool restirEnabled = EngineContext::Render()->IsPassEnabled(RESTIR_DI_PASS) ||
                         EngineContext::Render()->IsPassEnabled(RESTIR_GI_PASS);

    bool diffuseEnabled = restirEnabled &&
                          !EngineContext::Render()->IsPassEnabled(SVGF_PASS);

    bool specularEnabled = EngineContext::Render()->IsPassEnabled(SSSR_PASS);

    // 太阳影SIGMA链——镜像DeferredLightingPass装配条件（其Build块门=!RESTIR_DI && !RT_BASE && !PT，
    // 且太阳出图结构性依赖本pass开启：本pass关=无人跑SIGMA/merge不加太阳项；两处条件互指，改一处必查另一处）
    auto dirLight = EngineContext::Render()->GetLightManager()->GetDirectionalLight();
    bool hasSun = dirLight && dirLight->Enable();
    bool shadowEnabled = IsEnabled() && hasSun &&
                         EngineContext::Render()->IsPassEnabled(DEFERRED_LIGHTING_PASS) &&
                         !EngineContext::Render()->IsPassEnabled(RESTIR_DI_PASS) &&
                         !EngineContext::Render()->IsPassEnabled(PATH_TRACING_PASS) &&
                         !EngineContext::Render()->IsPassEnabled(RAY_TRACING_BASE_PASS);

    RDGTextureHandle sunDirect;           // SIGMA输入+太阳直射（gate内取，deferred恒先建）
    RDGTextureHandle sunTranslucency;     // 变体刀：IN_TRANSLUCENCY（lit旗标，deferred恒建）
    RDGTextureHandle sunShadowDenoised;   // SIGMA输出（gate内建，shadowEnabled时）

    if( IsEnabled() &&
        (diffuseEnabled || specularEnabled || shadowEnabled) &&
        !EngineContext::Render()->IsPassEnabled(PATH_TRACING_PASS) &&
        !EngineContext::Render()->IsPassEnabled(RAY_TRACING_BASE_PASS))
    {
        Extent2D windowExtent = EngineContext::Render()->GetWindowsExtent();
        auto camera = EngineContext::World()->GetActiveScene()->GetActiveCamera();

        setting.denoisedOnly = (EngineContext::Render()->IsPassEnabled(RESTIR_DI_PASS) || denoisedOnly) ? 1 : 0;
        setting.specularOnly = !diffuseEnabled ? 1 : 0;
        setting.restirEnabled = restirEnabled ? 1 : 0;

        RDGTextureHandle diffuse                = builder.GetTexture("G-Buffer Diffuse/Metallic");
        RDGTextureHandle normal                 = builder.GetTexture("G-Buffer Normal/Roughness");
        RDGTextureHandle specularF0             = builder.GetTexture("G-Buffer Specular F0/Roughness");
        RDGTextureHandle velocity               = builder.GetTexture("G-Buffer Velocity");
        RDGTextureHandle depth                  = builder.GetTexture("Depth");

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

        // RDGTextureHandle confidence = builder.CreateTexture("NRD Confidence")
        //     .Import(confidenceTexture, frameIndex == 0 ? RESOURCE_STATE_UNDEFINED : RESOURCE_STATE_SHADER_RESOURCE)
        //     .Finish();

        RDGTextureHandle nrdNormal = builder.CreateTexture("NRD Normal/Roughness")
            .Exetent({ windowExtent.width, windowExtent.height, 1 })    
            //.Format(FORMAT_R8G8B8A8_UNORM)
            .Format(FORMAT_R8G8B8A8_SNORM)
            //.Format(FORMAT_A2R10G10B10_UNORM)
            //.Format(FORMAT_R16G16B16A16_UNORM)
            //.Format(FORMAT_R16G16B16A16_SNORM)
            //.Format(FORMAT_R16G16B16A16_SFLOAT)
            .ArrayLayers(1)
            .MipLevels(1)
            .MemoryUsage(MEMORY_USAGE_GPU_ONLY)
            .AllowReadWrite()
            .AllowConcurrent({ QUEUE_TYPE_GRAPHICS,QUEUE_TYPE_COMPUTE })
            .Finish();

        RDGTextureHandle nrdViewZ = builder.CreateTexture("NRD View Z")
            .Exetent({windowExtent.width, windowExtent.height, 1})
            .Format(FORMAT_R32_SFLOAT)
            .ArrayLayers(1)
            .MipLevels(1)
            .MemoryUsage(MEMORY_USAGE_GPU_ONLY)
            .AllowReadWrite()
            .AllowConcurrent({ QUEUE_TYPE_GRAPHICS,QUEUE_TYPE_COMPUTE })
            .Finish();

        RDGTextureHandle nrdOutDiffuse = builder.CreateTexture("GI Diffuse Denoised HDR")
            .Exetent({windowExtent.width, windowExtent.height, 1})
            .Format(EngineContext::Render()->GetHdrColorFormat())
            .ArrayLayers(1)
            .MipLevels(1)
            .MemoryUsage(MEMORY_USAGE_GPU_ONLY)
            .AllowReadWrite()
            .Finish();

        RDGTextureHandle nrdOutSpecular = builder.CreateTexture("GI Specular Denoised HDR")
            .Exetent({windowExtent.width, windowExtent.height, 1})
            .Format(EngineContext::Render()->GetHdrColorFormat())
            .ArrayLayers(1)
            .MipLevels(1)
            .MemoryUsage(MEMORY_USAGE_GPU_ONLY)
            .AllowReadWrite()
            .Finish();

        RDGTextureHandle nrdOutDebug = builder.CreateTexture("NRD Out Debug")   // TODO
            .Exetent({windowExtent.width, windowExtent.height, 1})
            .Format(EngineContext::Render()->GetHdrColorFormat())
            .ArrayLayers(1)
            .MipLevels(1)
            .MemoryUsage(MEMORY_USAGE_GPU_ONLY)
            .AllowReadWrite()
            .Finish();

        // b-2: 太阳影链资源
        sunDirect = builder.GetTexture("Sun Direct Noisy HDR");    // deferred(枚举158)先建，恒在
        sunTranslucency = builder.GetTexture("Sun Translucency Noisy");    // 变体刀：deferred同段恒建
        if(shadowEnabled)
            sunShadowDenoised = builder.CreateTexture("Sun Shadow Denoised")
                .Import(sunShadowTexture)    // 持久刀：跨帧存活的物理后背（布局动态记载制接稳态）
                .Finish();

        NRDSetting specSetting = setting;  specSetting.side = 1;   // view_z仅打包specular输入
        NRDSetting diffSetting = setting;  diffSetting.side = 2;   // view_z仅打包diffuse输入
        NRDSetting shadowViewZSetting = setting;  shadowViewZSetting.side = 3;   //仅viewZ+normal（SIGMA无辐射打包）

        if(specularEnabled)
        {
            RDGTextureHandle sssrResolve = builder.GetTexture("SSSR Resolve");

            RDGComputePassHandle pass2 = builder.CreateComputePass(GetName() + " Copy SSSR")
                .AddFlag(RDGPassFlags::ForceGraphicsQueue)
                .RootSignature(copySssrRootSignature)
                .Shaders({computeShader[2].shader})
                .ReadWrite(2, SET2_BINDING_DI_SPECULAR_COLOR, 0, restirSpecularColor)
                .ReadWrite(2, SET2_BINDING_SSSR_RESOLVE, 0, sssrResolve)   
                .Execute([this, specSetting, windowExtent](RDGPassContext context) mutable {

                    RHICommandListRef command = context.command;
                    command->SetComputePipeline(computePipeline[2]);
                    command->BindDescriptorSet(EngineContext::RenderResource()->GetPerFrameDescriptorSet(), 0);
                    command->BindDescriptorSet(EngineContext::RenderResource()->GetPoolDescriptorSet(), 1);
                    command->BindDescriptorSet(context.descriptors[2], 2);
                    command->PushConstants(&specSetting, sizeof(specSetting), SHADER_FREQUENCY_COMPUTE);
                    command->Dispatch(  Math::CeilDivide(windowExtent.width, 16),
                                        Math::CeilDivide(windowExtent.height, 16),
                                        1);
                })
                .Finish();
        }

        if(diffuseEnabled)
        {
            RDGComputePassHandle pass = builder.CreateComputePass(GetName() + " Generate View Z")
                .RootSignature(viewZRootSignature)
                .Shaders({computeShader[0].shader})
                .Read(2, SET2_BINDING_HISTORY_DEPTH, 0, depth, VIEW_TYPE_2D, {TEXTURE_ASPECT_DEPTH, 0, 1, 0, 1})
                .Read(2, SET2_BINDING_GBUFFER_DIFFUSE_METALLIC, 0, diffuse)
                .Read(2, SET2_BINDING_GBUFFER_NORMAL_ROUGHNESS, 0, normal)
                .Read(2, SET2_BINDING_GBUFFER_SPECULAR_F0_ROUGHNESS, 0, specularF0)
                .ReadWrite(2, SET2_BINDING_DI_DIFFUSE_COLOR, 0, restirDiffuseColor)
                .ReadWrite(2, SET2_BINDING_NRD_VIEW_Z, 0, nrdViewZ)
                .ReadWrite(2, SET2_BINDING_NRD_NORMAL, 0, nrdNormal)
                .Execute([this, diffSetting, windowExtent](RDGPassContext context) mutable {  

                    RHICommandListRef command = context.command;
                    command->SetComputePipeline(computePipeline[0]);
                    command->BindDescriptorSet(EngineContext::RenderResource()->GetPerFrameDescriptorSet(), 0);
                    command->BindDescriptorSet(EngineContext::RenderResource()->GetPoolDescriptorSet(), 1);
                    command->BindDescriptorSet(context.descriptors[2], 2);
                    command->PushConstants(&diffSetting, sizeof(diffSetting), SHADER_FREQUENCY_COMPUTE);
                    command->Dispatch(  Math::CeilDivide(windowExtent.width, 16),
                                        Math::CeilDivide(windowExtent.height, 16),
                                        1);
                })
                .Finish();
        }
        else if(shadowEnabled)  
        {
            RDGComputePassHandle pass = builder.CreateComputePass(GetName() + " Generate View Z Shadow")
                .RootSignature(viewZRootSignature)
                .Shaders({computeShader[0].shader})
                .Read(2, SET2_BINDING_HISTORY_DEPTH, 0, depth, VIEW_TYPE_2D, {TEXTURE_ASPECT_DEPTH, 0, 1, 0, 1})
                .Read(2, SET2_BINDING_GBUFFER_DIFFUSE_METALLIC, 0, diffuse)
                .Read(2, SET2_BINDING_GBUFFER_NORMAL_ROUGHNESS, 0, normal)
                .Read(2, SET2_BINDING_GBUFFER_SPECULAR_F0_ROUGHNESS, 0, specularF0)
                .ReadWrite(2, SET2_BINDING_DI_DIFFUSE_COLOR, 0, restirDiffuseColor)
                .ReadWrite(2, SET2_BINDING_NRD_VIEW_Z, 0, nrdViewZ)
                .ReadWrite(2, SET2_BINDING_NRD_NORMAL, 0, nrdNormal)
                .Execute([this, shadowViewZSetting, windowExtent](RDGPassContext context) mutable {
                    RHICommandListRef command = context.command;
                    command->SetComputePipeline(computePipeline[0]);
                    command->BindDescriptorSet(EngineContext::RenderResource()->GetPerFrameDescriptorSet(), 0);
                    command->BindDescriptorSet(EngineContext::RenderResource()->GetPoolDescriptorSet(), 1);
                    command->BindDescriptorSet(context.descriptors[2], 2);
                    command->PushConstants(&shadowViewZSetting, sizeof(shadowViewZSetting), SHADER_FREQUENCY_COMPUTE);
                    command->Dispatch(  Math::CeilDivide(windowExtent.width, 16),
                                        Math::CeilDivide(windowExtent.height, 16),
                                        1);
                })
                .Finish();
        }

        {
            integrationSpec.NewFrame();
            integrationDiff.NewFrame();
            integrationShadow.NewFrame();

            Mat4 view = camera->GetViewMatrix();    
            Mat4 proj = camera->GetProjectionMatrix();
            Mat4 prevView = camera->GetPrevViewMatrix();
            Mat4 prevProj = camera->GetPrevProjectionMatrix();
            
            commonSettings.frameIndex = frameIndex++;
            memcpy(commonSettings.viewToClipMatrixPrev, prevProj.array().data(), 16 * sizeof(float));
            memcpy(commonSettings.viewToClipMatrix, proj.array().data(), 16 * sizeof(float));
            memcpy(commonSettings.worldToViewMatrixPrev, prevView.array().data(), 16 * sizeof(float));
            memcpy(commonSettings.worldToViewMatrix, view.array().data(), 16 * sizeof(float));
            commonSettings.motionVectorScale[0] = setting.motionVectorScaleX;
            commonSettings.motionVectorScale[1] = setting.motionVectorScaleY;
            commonSettings.motionVectorScale[2] = setting.motionVectorScaleZ;  
            commonSettings.isMotionVectorInWorldSpace = false;
            commonSettings.isHistoryConfidenceAvailable = false;
            commonSettings.isDisocclusionThresholdMixAvailable = false;
            commonSettings.isBaseColorMetalnessAvailable = false;   // G-Buffer diffuse.a已从metallic改为transparent，metalness语义作废（拼积木布局S1）
            commonSettings.splitScreen = setting.splitScreen;
            commonSettings.resourceSize[0] = (uint16_t)windowExtent.width;
            commonSettings.resourceSize[1] = (uint16_t)windowExtent.height;
            commonSettings.resourceSizePrev[0] = (uint16_t)windowExtent.width;
            commonSettings.resourceSizePrev[1] = (uint16_t)windowExtent.height;
            commonSettings.rectSize[0] = (uint16_t)windowExtent.width;
            commonSettings.rectSize[1] = (uint16_t)windowExtent.height;
            commonSettings.rectSizePrev[0] =(uint16_t)windowExtent.width;
            commonSettings.rectSizePrev[1] = (uint16_t)windowExtent.height;
            commonSettings.viewZScale = 1.0f;
            commonSettings.denoisingRange = 1.0e4f;
            commonSettings.enableValidation = debug; // debug模式   
            integrationSpec.SetCommonSettings(commonSettings);
            integrationDiff.SetCommonSettings(commonSettings);
            integrationShadow.SetCommonSettings(commonSettings);
    
            relaxSettings.enableAntiFirefly = setting.enableAntiFirefly > 0;
            relaxSettings.checkerboardMode = nrd::CheckerboardMode::OFF;
            // relaxSettings.atrousIterationNum = 3;
            integrationSpec.SetDenoiserSettings(0, &relaxSettings);        // RELAX_SPECULAR（实例内唯一denoiser，id=0）

            reblurSettings.hitDistanceParameters = {};
            reblurSettings.enableAntiFirefly = setting.enableAntiFirefly > 0;
            integrationDiff.SetDenoiserSettings(0, &reblurSettings);       // REBLUR_DIFFUSE

            if(specularEnabled)
            {
                NRDResourceSnapshot specSnapshot = {};
                specSnapshot.SetResource(nrd::ResourceType::IN_NORMAL_ROUGHNESS, nrdNormal);
                specSnapshot.SetResource(nrd::ResourceType::IN_MV, velocity);
                specSnapshot.SetResource(nrd::ResourceType::IN_SPEC_RADIANCE_HITDIST, restirSpecularColor);
                specSnapshot.SetResource(nrd::ResourceType::IN_VIEWZ, nrdViewZ);
                specSnapshot.SetResource(nrd::ResourceType::IN_BASECOLOR_METALNESS, diffuse);
                specSnapshot.SetResource(nrd::ResourceType::OUT_SPEC_RADIANCE_HITDIST, nrdOutSpecular);
                specSnapshot.SetResource(nrd::ResourceType::OUT_VALIDATION, nrdOutDebug);

                const nrd::Identifier specDenoisers[] = { 0 };
                integrationSpec.Denoise(builder, specDenoisers, 1, specSnapshot);
            }

            if(diffuseEnabled)
            {
                NRDResourceSnapshot diffSnapshot = {};
                diffSnapshot.SetResource(nrd::ResourceType::IN_NORMAL_ROUGHNESS, nrdNormal);
                diffSnapshot.SetResource(nrd::ResourceType::IN_MV, velocity);
                diffSnapshot.SetResource(nrd::ResourceType::IN_DIFF_RADIANCE_HITDIST, restirDiffuseColor);
                diffSnapshot.SetResource(nrd::ResourceType::IN_VIEWZ, nrdViewZ);
                diffSnapshot.SetResource(nrd::ResourceType::IN_BASECOLOR_METALNESS, diffuse);
                diffSnapshot.SetResource(nrd::ResourceType::OUT_DIFF_RADIANCE_HITDIST, nrdOutDiffuse);
                diffSnapshot.SetResource(nrd::ResourceType::OUT_VALIDATION, nrdOutDebug);

                const nrd::Identifier diffDenoisers[] = { 0 };
                integrationDiff.Denoise(builder, diffDenoisers, 1, diffSnapshot);
            }

            if(shadowEnabled)   
            {                   
                Vec3 front = dirLight->Front().normalized();
                sigmaSettings = {};
                sigmaSettings.lightDirection[0] = -front.x();
                sigmaSettings.lightDirection[1] = -front.y();
                sigmaSettings.lightDirection[2] = -front.z();
                sigmaSettings.maxStabilizedFrameNum = 5;
                integrationShadow.SetDenoiserSettings(0, &sigmaSettings);

                NRDResourceSnapshot shadowSnapshot = {};
                shadowSnapshot.SetResource(nrd::ResourceType::IN_PENUMBRA, sunDirect);
                shadowSnapshot.SetResource(nrd::ResourceType::IN_TRANSLUCENCY, sunTranslucency);  
                shadowSnapshot.SetResource(nrd::ResourceType::IN_NORMAL_ROUGHNESS, nrdNormal);
                shadowSnapshot.SetResource(nrd::ResourceType::IN_VIEWZ, nrdViewZ);
                shadowSnapshot.SetResource(nrd::ResourceType::IN_MV, velocity);   
                shadowSnapshot.SetResource(nrd::ResourceType::OUT_SHADOW_TRANSLUCENCY, sunShadowDenoised);

                const nrd::Identifier shadowDenoisers[] = { 0 };
                integrationShadow.Denoise(builder, shadowDenoisers, 1, shadowSnapshot);
            }
        }

        if(debug)
        {
            RDGCopyPassHandle copy = builder.CreateCopyPass(GetName() + " Debug")
                .From(nrdOutDebug)
                .To(builder.GetOrCreateTexture("Noisy HDR Color")
                    .Exetent({windowExtent.width, windowExtent.height, 1})
                    .Format(EngineContext::Render()->GetHdrColorFormat())
                    .ArrayLayers(1)
                    .MipLevels(1)
                    .MemoryUsage(MEMORY_USAGE_GPU_ONLY)
                    .AllowReadWrite()
                    .AllowRenderTarget()
                    .Finish())
                .Finish();
        }
        
    }
    else 
	    frameIndex = 0;

    // ———— GI Merge（命名流程刀：DI/GI分通道正式合并点，Noisy HDR Color唯一写入者）————
    // 无条件执行（GI关闭=DI直拷；PT/RTBase经边序在其后覆写）；降噪位可插拔（NRD/SVGF/自研链）
    if(!debug)
    {
        bool gatePassed = IsEnabled() && (diffuseEnabled || specularEnabled) &&
                          !EngineContext::Render()->IsPassEnabled(PATH_TRACING_PASS) &&
                          !EngineContext::Render()->IsPassEnabled(RAY_TRACING_BASE_PASS);
        bool giDiffuseAvail = EngineContext::Render()->IsPassEnabled(RESTIR_GI_PASS) ||
                              (gatePassed && diffuseEnabled);    // 噪声源在（restir_gi写，或restir_di经共享通道写）
        bool giSpecularAvail = EngineContext::Render()->IsPassEnabled(SSSR_PASS);
        bool denoiseDiffRan = gatePassed && diffuseEnabled &&
                              !EngineContext::Render()->IsPassEnabled(SVGF_PASS);   // REBLUR写了Denoised
        bool denoiseSpecRan = gatePassed && specularEnabled;                        // RELAX写了Denoised
        bool svgfDiffRan = EngineContext::Render()->IsPassEnabled(SVGF_PASS) &&
                           EngineContext::Render()->IsPassEnabled(RESTIR_GI_PASS);  // SVGF写了Denoised

        Extent2D windowExtent = EngineContext::Render()->GetWindowsExtent();

        RDGTextureHandle diNoisy = builder.GetTexture("DI Noisy HDR Color");
        RDGTextureHandle outColor = builder.GetOrCreateTexture("Noisy HDR Color")
            .Exetent({windowExtent.width, windowExtent.height, 1})
            .Format(EngineContext::Render()->GetHdrColorFormat())
            .ArrayLayers(1)
            .MipLevels(1)
            .MemoryUsage(MEMORY_USAGE_GPU_ONLY)
            .AllowReadWrite()
            .AllowRenderTarget()
            .Finish();

        RDGTextureHandle diffInput = diNoisy;    // 哑元（addDiffuse=0时shader不读）
        RDGTextureHandle specInput = diNoisy;
        if(denoiseDiffRan || svgfDiffRan)    diffInput = builder.GetTexture("GI Diffuse Denoised HDR");
        else if(giDiffuseAvail)              diffInput = builder.GetTexture("GI Diffuse Noisy HDR");
        if(denoiseSpecRan)                   specInput = builder.GetTexture("GI Specular Denoised HDR");
        else if(giSpecularAvail)             specInput = builder.GetTexture("GI Specular Noisy HDR");

        GIMergeSetting merge = {};
        merge.addDiffuse      = (giDiffuseAvail || denoiseDiffRan || svgfDiffRan) ? 1 : 0;
        merge.addSpecular     = (giSpecularAvail || denoiseSpecRan) ? 1 : 0;
        merge.unpackDiffuse   = denoiseDiffRan ? 1 : 0;
        merge.unpackSpecular  = denoiseSpecRan ? 1 : 0;
        merge.demodulate      = (denoiseDiffRan || denoiseSpecRan) ? setting.demodulate : 0;  // 无降噪fallback不加demod（旧mode0口径）
        merge.applySunShadow  = shadowEnabled ? 1 : 0;   // b-2: 太阳影链在绑（0=双哑元不读）

        RDGTextureHandle diffuse = builder.GetTexture("G-Buffer Diffuse/Metallic");    // demod用（哑元场景也绑，[branch]守卫）

        RDGTextureHandle sunDirectIn = shadowEnabled ? sunDirect : diNoisy;           // b-2哑元（applySunShadow=0不读）
        RDGTextureHandle sunShadowIn = shadowEnabled ? sunShadowDenoised : diNoisy;

        builder.CreateComputePass("GI Merge")
            .RootSignature(combineRootSignature)
            .Shaders({computeShader[1].shader})
            .ReadWrite(2, SET2_BINDING_FINAL_COLOR, 0, diNoisy)          // 读侧=DI终值
            .ReadWrite(2, SET2_BINDING_OUT_COLOR, 0, outColor)           // 写侧=合并输出（唯一写入者）
            .Read(2, SET2_BINDING_NRD_OUT_DIFFUSE, 0, diffInput)
            .Read(2, SET2_BINDING_NRD_OUT_SPECULAR, 0, specInput)
            .Read(2, SET2_BINDING_SUN_DIRECT_TEX, 0, sunDirectIn)
            .Read(2, SET2_BINDING_SUN_SHADOW_DENOISED, 0, sunShadowIn)   // 11-11旁路撤销：gi_merge恢复读降噪影（shader侧同步复装=spv接口表有此槽）
            .Read(2, SET2_BINDING_GBUFFER_DIFFUSE_METALLIC, 0, diffuse)
            .Read(2, SET2_BINDING_HISTORY_DEPTH, 0, builder.GetTexture("Depth"))   // 天空早退判等（12-09黑楔NaN案：NRD对sky区无权产出）
            .Execute([this, merge, windowExtent](RDGPassContext context) mutable {
                RHICommandListRef command = context.command;
                command->SetComputePipeline(computePipeline[1]);
                command->BindDescriptorSet(EngineContext::RenderResource()->GetPerFrameDescriptorSet(), 0);
                command->BindDescriptorSet(EngineContext::RenderResource()->GetPoolDescriptorSet(), 1);
                command->BindDescriptorSet(context.descriptors[2], 2);
                command->PushConstants(&merge, sizeof(GIMergeSetting), SHADER_FREQUENCY_COMPUTE);
                command->Dispatch(  Math::CeilDivide(windowExtent.width, 16),
                                    Math::CeilDivide(windowExtent.height, 16), 1);
            })
            .Finish();
    }
}