#include "DepthPass.h"
#include "Function/Global/EngineContext.h"
#include "Function/Render/RDG/RDGHandle.h"
#include "Function/Render/RHI/RHIStructs.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

// ———— 收集/展开政策自持（12-09位卡刀：基类零路由状态，机器=基类原实现下放，判据=本pass桶）————

void DepthPassProcessor::OnCollectBatch(const MeshBatch& batch)
{
    if(batch.relevance.bSky) return;                                     // 刀2排天：sky深度改由SkyPass写（契约值不变）
    if(!(batch.relevance.bOpaque || batch.relevance.bMasked)) return;   // Z prepass=不透明+masked（段级判据12-13）
    AddBatch(batch);
}

// 表2填写壳（★12-13对账刀：栏号字面声明于重载处——Map两表+本pass收下批遍历+cell定位+调父类骨架FillRecipe）
void DepthPassProcessor::OnFillRecipe()
{
    constexpr uint32_t binCol = BinColOfMeshPass(MESH_DEPTH_PASS);   // 本pass栏号（身份字面声明）
    auto& rrm = *EngineContext::RenderResource();
    const uint32_t* verdictCells = (const uint32_t*)rrm.GetVerdictTableBuffer()->Map();
    BinRecipe* recipes = (BinRecipe*)rrm.GetRecipeTableBuffer()->Map();
    const auto& rmm = *EngineContext::Render()->GetMeshManager();
    for(const MeshBatch& batch : batches)
    {
        if(batch.primitiveID == 0xFFFFFFFFu || !batch.flattenModel) continue;
        if(rmm.GetVerdictRecordCount() <= batch.primitiveID) continue;
        const auto& rec = rmm.GetVerdictRecord(batch.primitiveID);
        if(!(rec.meshPassMask & (1u << binCol))) continue;      // 该栏从未判决=全INVALID
        const uint32_t cell = verdictCells[rec.binTableOffset + binCol * MAX_SECTION_COUNT_PER_COMPONENT + batch.sectionIndex];
        if(cell == 0xFFFF) continue;                            // 本pass不要此段（判决INVALID）
        BinRecipe r = {};
        FillRecipe(r, batch);                                   // 配方内容=父类骨架（四列零差异）
        recipes[cell] = r;
    }
}

// ★刀5退役：OnBuildDrawInfo整体消亡（nanite分支=名单发射机器最后读者；caseA分支刀4已退）——
// nanite簇管线注册改道循环2经RegisterMaterialPipeline(clusterRender=true)（配方execSet来源），行来源=traversal票据直出

RHIGraphicsPipelineRef DepthPassProcessor::OnCreatePipeline(const DrawPipelineState& pipelineState)
{
    RHIGraphicsPipelineInfo pipelineInfo = {};

    // 基底按clusterRender切换（原Init两套预建管线的信息内联至此——12-08预建成员退役）
    if(pipelineState.clusterRender) pipelineInfo.vertexShader = pass->clusterVertexShader.shader;
    else                            pipelineInfo.vertexShader = pass->vertexShader.shader;
    pipelineInfo.geometryShader = nullptr;
    pipelineInfo.fragmentShader = pass->fragmentShader.shader;
    pipelineInfo.primitiveType  = PRIMITIVE_TYPE_TRIANGLE_LIST;
    pipelineInfo.rasterizerState = { pipelineState.fillMode, pipelineState.cullMode, DEPTH_CLIP, 0.0f, 0.0f };
    pipelineInfo.depthStencilState = { pipelineState.depthCompare, pipelineState.depthTest, pipelineState.depthWrite };
    pipelineInfo.rootSignature = pass->rootSignature;
    pipelineInfo.depthStencilAttachmentFormat = EngineContext::Render()->GetDepthFormat();

    // 非空shader槽逐槽替换：skybox材质（skybox.vert非空槽顶掉depth.vert）自然建出天空深度管线
    //   （frag槽被skybox档案frag顶掉——depth-only无color RT，输出合法忽略）
    if(pipelineState.vertexShader)   pipelineInfo.vertexShader   = pipelineState.vertexShader;
    if(pipelineState.geometryShader) pipelineInfo.geometryShader = pipelineState.geometryShader;
    if(pipelineState.fragmentShader) pipelineInfo.fragmentShader = pipelineState.fragmentShader;

    return GraphicsPipelineCache::Get()->Allocate(pipelineInfo).pipeline;
}

void DepthPass::Init()
{
    meshPassProcessor = std::make_shared<DepthPassProcessor>(this);
    MeshPass::Init();

    auto backend = EngineContext::RHI();

    vertexShader        = Shader(EngineContext::File()->ShaderPath() + "depth/depth.vert.spv", SHADER_FREQUENCY_VERTEX);
    clusterVertexShader = Shader(EngineContext::File()->ShaderPath() + "depth/depth_cluster.vert.spv", SHADER_FREQUENCY_VERTEX);
    fragmentShader      = Shader(EngineContext::File()->ShaderPath() + "depth/depth.frag.spv", SHADER_FREQUENCY_FRAGMENT);

    RHIRootSignatureInfo rootSignatureInfo = {};
    rootSignatureInfo.AddEntry(EngineContext::RenderResource()->GetPerFrameRootSignature()->GetInfo())
                     .AddEntry(EngineContext::RenderResource()->GetBindlessRootSignature()->GetInfo())
                     .AddEntry(EngineContext::RenderResource()->GetSet2RootSignature()->GetInfo());
    rootSignatureInfo.AddPushConstant({ 16, SHADER_FREQUENCY_VERTEX });     // v2摊平mesh段模型级钥匙{vertexID,indexID,primitiveInstanceID,pad}     
    rootSignature = backend->CreateRootSignature(rootSignatureInfo);

    RHIGraphicsPipelineInfo pipelineInfo = {};
    pipelineInfo.vertexShader       = vertexShader.shader;
    pipelineInfo.fragmentShader     = fragmentShader.shader;
    pipelineInfo.rootSignature      = rootSignature;
    pipelineInfo.primitiveType      = PRIMITIVE_TYPE_TRIANGLE_LIST;
    pipelineInfo.rasterizerState    = { FILL_MODE_SOLID, CULL_MODE_BACK, DEPTH_CLIP, 0.0f, 0.0f };
    pipelineInfo.depthStencilState              = { COMPARE_FUNCTION_LESS_EQUAL, true, true };
    pipelineInfo.depthStencilAttachmentFormat   = EngineContext::Render()->GetDepthFormat();
    // 预建管线已退役（12-08三桶化）：OnCreatePipeline按基底+逐槽替换现场Allocate（缓存去重），pass不再持默认管线实例

    // 深度金字塔compute域（12-08合并刀：原DepthPyramidPass::Init迁入——RS含set2+bindless+pushconstant，与图形域RS分立）
    pyramidComputeShader = Shader(EngineContext::File()->ShaderPath() + "depth/depth_pyramid.comp.spv", SHADER_FREQUENCY_COMPUTE);

    RHIRootSignatureInfo pyramidRSInfo = {};
    pyramidRSInfo.AddEntry(EngineContext::RenderResource()->GetSet2RootSignature()->GetInfo())
                 .AddEntry(EngineContext::RenderResource()->GetBindlessRootSignature()->GetInfo())
                 .AddPushConstant({sizeof(DepthPyramidSetting), SHADER_FREQUENCY_COMPUTE});
    pyramidRootSignature = backend->CreateRootSignature(pyramidRSInfo);

    RHIComputePipelineInfo pyramidPipelineInfo = {};
    pyramidPipelineInfo.rootSignature      = pyramidRootSignature;
    pyramidPipelineInfo.computeShader      = pyramidComputeShader.shader;
    pyramidPipeline = backend->CreateComputePipeline(pyramidPipelineInfo);
}   

void DepthPass::Build(RDGBuilder& builder) 
{
    RDGTextureHandle depth = builder.CreateTexture("Depth")
        .Import(EngineContext::RenderResource()->GetDepthTexture())
        .Finish();

    RDGTextureHandle prevDepth = builder.CreateTexture("Previous Depth")
        .Import(EngineContext::RenderResource()->GetPrevDepthTexture())
        .Finish();

    RDGCopyPassHandle copyPass = builder.CreateCopyPass(GetName() + " Copy")
        .From(depth)
        .To(prevDepth)
        .Finish();

    std::string cmdIndex = " [" + std::to_string(MESH_DEPTH_PASS) + "]";   // ★12-15 j退役：[i][0]→[i]（节点名随单例化退化）

    // 2d树遍历：页节点由ClusterCullPass单点创建，此处GetBuffer接线（深度槽与GBuffer槽同走树遍历=选层一致）
    RDGBufferHandle nanitePages = builder.GetBuffer("Nanite Pages");

    RDGRenderPassHandle pass = builder.CreateRenderPass(GetName())
        .DepthStencil(depth, ATTACHMENT_LOAD_OP_CLEAR, ATTACHMENT_STORE_OP_STORE, 1.0f, 0)
        .ReadIndirect(builder.GetBuffer("Mesh Draw Commands" + cmdIndex))
        .ReadIndirect(builder.GetBuffer("Mesh Dgc Meta" + cmdIndex))            // execCount（12-06自DATAS迁独立meta buffer；COMMAND_PREPROCESS读——Cluster Dgc Meta行同 purpose）
        .ReadIndirect(builder.GetBuffer("Clusrter Draw Commands" + cmdIndex))
        .ReadIndirect(builder.GetBuffer("Cluster Dgc Meta" + cmdIndex))         // Execute的sequenceCount源（COMMAND_PREPROCESS读）
        .ReadIndirect(builder.GetBuffer("Cluster Preprocess" + cmdIndex))       // 汇编产物（COMMAND_PREPROCESS读写）
        .RootSignature(rootSignature)
        .Shaders({vertexShader.shader, clusterVertexShader.shader, fragmentShader.shader})     // S5-C：聚合补声明（检测锚=引用shader使用面vs实际边）
        .Read(2, SET2_BINDING_CLUSTER_DRAW_INFOS_READ, 0, builder.GetBuffer("Clusrter Draw Commands" + cmdIndex), 0, 0)   // 12-13侧表退役：b13同位换绑簇行域（vert读行自由格钥匙）
        .Read(2, SET2_BINDING_NANITE_PAGES, 0, nanitePages)
        .Execute([&](RDGPassContext context) {

            Extent2D windowExtent = EngineContext::Render()->GetWindowsExtent();

            RHICommandListRef command = context.command;
            auto meshExec = meshPassProcessor->GetMeshDgcExecution();
            if(!meshExec) return;   // 本pass无桶=无绘制（描述符绑定硬依赖当前管线layout，整段跳过）

            // layout解析锚：BindDescriptorSet硬依赖当前管线（DGC绘制侧无含义；绑定侧必需）
            command->SetGraphicsPipeline(meshExec->GetInitialPipeline());
            command->SetViewport({0, 0}, {windowExtent.width, windowExtent.height});
            command->SetScissor({0, 0}, {windowExtent.width, windowExtent.height});
            command->SetDepthBias(0.0f,
                                    0.0f,
                                    0.0f);
            command->BindDescriptorSet(EngineContext::RenderResource()->GetPerFrameDescriptorSet(), 0);
            command->BindDescriptorSet(EngineContext::RenderResource()->GetPoolDescriptorSet(), 1);
            command->BindDescriptorSet(context.descriptors[2], 2);

            meshPassProcessor->Draw(command);
        })
        .Finish();

    // 深度金字塔（12-08合并刀：原独立DepthPyramidPass并入——子pass序=深度写完→金字塔降采样；
    // Min/Max两遍，每遍mipLevels个compute子pass）
    RDGTextureHandle depthMin = builder.GetOrCreateTexture("Depth Min")
        .Import(EngineContext::RenderResource()->GetDepthPyramidTexture(0))
        .Finish();

    RDGTextureHandle depthMax = builder.GetOrCreateTexture("Depth Max")
        .Import(EngineContext::RenderResource()->GetDepthPyramidTexture(1))
        .Finish();

    BuildPyramid(builder, 0, depthMin);
    BuildPyramid(builder, 1, depthMax);
}

// 原DepthPyramidPass::Build(builder, mode, depthMip)整迁（12-08合并刀）
// 子pass名=GetName()拼接（"Depth Min [i]"/"Depth Max [i]"，原"Depth Pyramid Min/Max [i]"）
void DepthPass::BuildPyramid(RDGBuilder& builder, uint32_t mode, RDGTextureHandle depthMip)
{
    Extent2D windowExtent = EngineContext::Render()->GetWindowsExtent();
    int mipLevels = (std::floor(std::log2(std::max(windowExtent.width, windowExtent.height)))) + 1;

    RDGTextureHandle depth = builder.GetTexture("Depth");

    for(int i = 0; i < mipLevels; i++)
    {
        std::string minmax = (mode == 0) ? " Min" : " Max";
        std::string index = " [" + std::to_string(i) + "]";

        auto passBuilder = builder.CreateComputePass(GetName() + minmax + index)
            .PassIndex(i, mode)
            .AddFlag(RDGPassFlags::ForceGraphicsQueue)
            .RootSignature(pyramidRootSignature)
            .Shaders({pyramidComputeShader.shader})
            .Read(2, SET2_BINDING_DEPTH_PYRAMID_LAST_MIP, 0, (i == 0) ? depth : depthMip, VIEW_TYPE_2D, { (i == 0) ? TEXTURE_ASPECT_DEPTH : TEXTURE_ASPECT_COLOR, (uint32_t)(std::max(i - 1, 0)), 1, 0, 1 })
            .ReadWrite(2, SET2_BINDING_DEPTH_PYRAMID_CURRENT_MIP, 0, depthMip, VIEW_TYPE_2D, { TEXTURE_ASPECT_COLOR, (uint32_t)i, 1, 0, 1})
            .Execute([&](RDGPassContext context) {

                Extent2D extent = EngineContext::Render()->GetWindowsExtent();
                int mipLevel    = context.passIndex[0];
                extent.width    = std::max((int)std::ceil(extent.width / (std::pow(2, mipLevel) * 16)), 1);
                extent.height   = std::max((int)std::ceil(extent.height / (std::pow(2, mipLevel) * 16)), 1);

                DepthPyramidSetting passSetting = {};
                passSetting.mode = context.passIndex[1];
                passSetting.mipLevel = mipLevel;

                RHICommandListRef command = context.command;
                command->SetComputePipeline(pyramidPipeline);
                command->BindDescriptorSet(context.descriptors[2], 2);
                command->BindDescriptorSet(EngineContext::RenderResource()->GetPoolDescriptorSet(), 1);
                command->PushConstants(&passSetting, sizeof(DepthPyramidSetting), SHADER_FREQUENCY_COMPUTE);
                command->Dispatch(  extent.width,   // 已经除过local_size了
                                    extent.height,
                                    1);
            });

        passBuilder.Finish();
    }
}
