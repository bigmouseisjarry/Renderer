#include "SSSRPass.h"
#include "Function/Global/Definations.h"
#include "Function/Global/EngineContext.h"
#include "Function/Render/RHI/RHIStructs.h"
#include "Function/Render/RenderPass/RenderPass.h"
#include <cstdint>

void SSSRPass::Init()
{
    auto backend = EngineContext::RHI();

    computeShader[0] = Shader(EngineContext::File()->ShaderPath() + "sssr/stochastic_ssr_trace.comp.spv", SHADER_FREQUENCY_COMPUTE);
    computeShader[1] = Shader(EngineContext::File()->ShaderPath() + "sssr/stochastic_ssr_resolve.comp.spv", SHADER_FREQUENCY_COMPUTE);
    computeShader[2] = Shader(EngineContext::File()->ShaderPath() + "sssr/stochastic_ssr_combine.comp.spv", SHADER_FREQUENCY_COMPUTE);

    RHIRootSignatureInfo rootSignatureInfo = {};
    rootSignatureInfo.AddEntry(EngineContext::RenderResource()->GetPerFrameRootSignature()->GetInfo())
                     .AddEntry(EngineContext::RenderResource()->GetBindlessRootSignature()->GetInfo())
                     .AddEntry(EngineContext::RenderResource()->GetSet2RootSignature()->GetInfo())       
                                                                                                                                                                                                                                                                                                                                                .AddPushConstant({sizeof(SSSRSetting), SHADER_FREQUENCY_COMPUTE});
    rootSignature = backend->CreateRootSignature(rootSignatureInfo);

    RHIComputePipelineInfo pipelineInfo     = {};
    pipelineInfo.rootSignature              = rootSignature;
    for(int i = 0; i < 3; i++)
    {
        pipelineInfo.computeShader              = computeShader[i].shader;
        computePipeline[i]   = backend->CreateComputePipeline(pipelineInfo);
    }
}

void SSSRPass::Build(RDGBuilder& builder) 
{
    if( IsEnabled() &&
        EngineContext::Render()->IsPassEnabled(NRD_PASS) &&     // filter时域fallback退役后SSSR整链依赖NRD（RELAX+copy_sssr）——NRD关则本pass不装配
        !EngineContext::Render()->IsPassEnabled(RAY_TRACING_BASE_PASS) &&
        !EngineContext::Render()->IsPassEnabled(PATH_TRACING_PASS))
    {
        Extent2D windowExtent = EngineContext::Render()->GetWindowsExtent();

        RDGTextureHandle sssrHit = builder.CreateTexture("SSSR Hit Result")
            .Exetent({windowExtent.width, windowExtent.height, 1})
            .Format(EngineContext::Render()->GetHdrColorFormat())
            .ArrayLayers(1)
            .MipLevels(1)
            .MemoryUsage(MEMORY_USAGE_GPU_ONLY)
            .AllowReadWrite()
            .Finish();

        RDGTextureHandle sssrColor = builder.CreateTexture("SSSR Hit Color")
            .Exetent({windowExtent.width, windowExtent.height, 1})
            .Format(EngineContext::Render()->GetHdrColorFormat())
            .ArrayLayers(1)
            .MipLevels(1)
            .MemoryUsage(MEMORY_USAGE_GPU_ONLY)
            .AllowReadWrite()
            .Finish();

        RDGTextureHandle sssrResolve = builder.CreateTexture("SSSR Resolve")
            .Exetent({windowExtent.width, windowExtent.height, 1})
            .Format(EngineContext::Render()->GetHdrColorFormat())
            .ArrayLayers(1)
            .MipLevels(1)
            .MemoryUsage(MEMORY_USAGE_GPU_ONLY)
            .AllowReadWrite()
            .Finish();

        // filter退役随删：SSSR History（时域累积图）/GI Specular Noisy（filter输出位，NRD侧copy_sssr自建）/reprojection句柄

        RDGTextureHandle lastFrameColor = builder.GetOrCreateTexture("Stable HDR Color History")
            .Import(EngineContext::RenderResource()->GetStableHDRColorTexture(1))     // 上一帧最终颜色（语义槽1）；与TAAPass同纹理同稳态
            .Finish();

        RDGTextureHandle inColorPyramid = builder.CreateTexture("SSSR Color Pyramid")
            .Exetent({windowExtent.width, windowExtent.height, 1})
            .Format(EngineContext::Render()->GetHdrColorFormat())
            .ArrayLayers(1)
            .MipLevels(0)       // 自动生成全mip
            .MemoryUsage(MEMORY_USAGE_GPU_ONLY)
            .AllowReadWrite()
            .Finish();

        RDGTextureHandle diffuse        = builder.GetTexture("G-Buffer Diffuse/Metallic");
        RDGTextureHandle normal         = builder.GetTexture("G-Buffer Normal/Roughness");
        RDGTextureHandle specularF0     = builder.GetTexture("G-Buffer Specular F0/Roughness");

        // 帧首即生成上帧颜色mip（copy源为持久import纹理，无帧内生产者依赖）
        RDGCopyPassHandle copyPass = builder.CreateCopyPass(GetName() + " Color Pyramid")
            .From(lastFrameColor)
            .To(inColorPyramid)
            .GenerateMips()
            .Finish();

        
        // cardUpdate已随SC退役

        RDGComputePassHandle pass0 = builder.CreateComputePass(GetName() + " Trace")
            .AddFlag(RDGPassFlags::ForceGraphicsQueue)
            .RootSignature(rootSignature)
            .Shaders({computeShader[0].shader})
            // 原MESH_CARD_READBACK写戳（考古见1daa5b3）
            // trace的lighting评估经light.glsl读TILE_LIGHTS(b102)，灯布局重构
            // 漏声明→池化陈货→GPU-AV实证null/OOB读（与ReSTIR GI Temporal Reuse同案）。见DeferredLightingPass:90
            .ReadWrite(2, SET2_BINDING_TILE_LIGHTS, 0, builder.GetBuffer("Tile Lights"))
            .Read(2, SET2_BINDING_HISTORY_DEPTH, 0, builder.GetTexture("Depth"))
            .ReadWrite(2, SET2_BINDING_SSSR_HIT_RESULT, 0, sssrHit)
            .Read(2, SET2_BINDING_HISTORY_DEPTH_PYRAMID, 0, builder.GetTexture("Depth Min"))
            .Read(2, SET2_BINDING_HISTORY_DEPTH_PYRAMID, 1, builder.GetTexture("Depth Max"), VIEW_TYPE_2D, {})
            .ReadWrite(2, SET2_BINDING_SSSR_HIT_COLOR, 0, sssrColor)
            .Read(2, SET2_BINDING_SSSR_IN_COLOR_PYRAMID, 0, inColorPyramid)
            .Read(2, SET2_BINDING_GBUFFER_DIFFUSE_METALLIC, 0, diffuse)
            .Read(2, SET2_BINDING_GBUFFER_NORMAL_ROUGHNESS, 0, normal)
            .Read(2, SET2_BINDING_GBUFFER_SPECULAR_F0_ROUGHNESS, 0, specularF0)
            .ReadAccelerationStructure(2, SET2_BINDING_TLAS, builder.GetBuffer("TLAS Storage"))
            // trace的RayQueryHitSurface解页（NANITE_PAGES命中属性/表2票据材质——刀5：FetchMaterialID退役，
            // 命中材质=A行表1票→col1 cell→配方；verdict/recipe节点=EmitDrawPass同帧已建，GetBuffer接线）
            .Read(2, SET2_BINDING_NANITE_PAGES, 0, builder.GetBuffer("Nanite Pages"))
            .Read(2, SET2_BINDING_BIN_VERDICT_TABLE, 0, builder.GetBuffer("Bin Verdict Table"))
            .Read(2, SET2_BINDING_BIN_RECIPE_TABLE, 0, builder.GetBuffer("Bin Recipe Table"))
            .Execute([&](RDGPassContext context) {

                Extent2D extent = EngineContext::Render()->GetWindowsExtent();

                RHICommandListRef command = context.command; 
                command->SetComputePipeline(computePipeline[0]);
                command->BindDescriptorSet(EngineContext::RenderResource()->GetPerFrameDescriptorSet(), 0);
                command->BindDescriptorSet(EngineContext::RenderResource()->GetPoolDescriptorSet(), 1);
                command->BindDescriptorSet(context.descriptors[2], 2);
                command->PushConstants(&setting, sizeof(SSSRSetting), SHADER_FREQUENCY_COMPUTE);
                command->Dispatch(  Math::CeilDivide(extent.width, 16),
                                    Math::CeilDivide(extent.height, 16), 
                                    1);
            })
            .Finish();

        RDGComputePassHandle pass1 = builder.CreateComputePass(GetName() + " Resolve")
            .AddFlag(RDGPassFlags::ForceGraphicsQueue)
            .RootSignature(rootSignature)
            .Shaders({computeShader[1].shader})           
            .Read(2, SET2_BINDING_HISTORY_DEPTH, 0, builder.GetTexture("Depth"))
            .ReadWrite(2, SET2_BINDING_SSSR_HIT_RESULT, 0, sssrHit)
            .ReadWrite(2, SET2_BINDING_SSSR_HIT_COLOR, 0, sssrColor)
            .ReadWrite(2, SET2_BINDING_SSSR_RESOLVE, 0, sssrResolve)
            // 金字塔绑定随mode0采样点退役而拆；BRDF_LUT随split-sum预积分回退而回绑
            .Read(2, SET2_BINDING_BRDF_LUT, 0, builder.GetTexture("BRDF LUT"))
            .Read(2, SET2_BINDING_GBUFFER_DIFFUSE_METALLIC, 0, diffuse)
            .Read(2, SET2_BINDING_GBUFFER_NORMAL_ROUGHNESS, 0, normal)
            .Read(2, SET2_BINDING_GBUFFER_SPECULAR_F0_ROUGHNESS, 0, specularF0)
            .Execute([&](RDGPassContext context) {       

                RHICommandListRef command = context.command; 
                command->SetComputePipeline(computePipeline[1]);
                command->BindDescriptorSet(EngineContext::RenderResource()->GetPerFrameDescriptorSet(), 0);
                command->BindDescriptorSet(EngineContext::RenderResource()->GetPoolDescriptorSet(), 1);
                command->BindDescriptorSet(context.descriptors[2], 2);
                command->PushConstants(&setting, sizeof(SSSRSetting), SHADER_FREQUENCY_COMPUTE);
                command->Dispatch(  Math::CeilDivide(EngineContext::Render()->GetWindowsExtent().width, 16), 
                                    Math::CeilDivide(EngineContext::Render()->GetWindowsExtent().height, 16), 
                                    1);
            })
            .Finish();


         RDGTextureHandle diNoisy = builder.GetTexture("DI Noisy HDR Color");
        
         builder.CreateComputePass(GetName() + " Combine")
             .RootSignature(rootSignature)
             .Shaders({computeShader[2].shader})
             .ReadWrite(2, SET2_BINDING_SSSR_RESOLVE, 0, sssrResolve)
             .ReadWrite(2, SET2_BINDING_OUT_COLOR, 0, diNoisy)
             .Execute([&](RDGPassContext context) {
                 RHICommandListRef command = context.command;
                 command->SetComputePipeline(computePipeline[2]);
                 command->BindDescriptorSet(EngineContext::RenderResource()->GetPerFrameDescriptorSet(), 0);
                 command->BindDescriptorSet(EngineContext::RenderResource()->GetPoolDescriptorSet(), 1);
                 command->BindDescriptorSet(context.descriptors[2], 2);
                 command->PushConstants(&setting, sizeof(SSSRSetting), SHADER_FREQUENCY_COMPUTE);
                 command->Dispatch(  Math::CeilDivide(EngineContext::Render()->GetWindowsExtent().width, 16),
                                     Math::CeilDivide(EngineContext::Render()->GetWindowsExtent().height, 16),
                                     1);
             })
             .Finish();
    }
}
