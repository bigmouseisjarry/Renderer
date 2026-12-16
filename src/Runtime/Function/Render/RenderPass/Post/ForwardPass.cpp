#include "ForwardPass.h"
#include "Function/Global/EngineContext.h"
#include "Function/Render/RDG/RDGBuilder.h"
#include "Function/Render/RHI/RHIStructs.h"
#include "Function/Render/RHI/VulkanRHI/VulkanUtil.h"
#include "Function/Render/RHI/VulkanRHI/VulkanRHI.h"     // ★P0 DGC沙盒临时include（Backend全定义；探针退役时撤）
#include "Function/Render/RenderResource/Material.h"
#include "Function/Render/RenderPass/MeshPass.h"
#include "Function/Render/RenderPass/RenderPass.h"
#include <memory>

// ———— 收集/展开政策自持（12-09位卡刀：基类零路由状态，机器=基类原实现下放，判据=本pass桶）————

void ForwardPassProcessor::OnCollectBatch(const MeshBatch& batch)
{
    if(!batch.relevance.bTranslucent) return;   // 前向透明=translucent桶（12-13段级收集刀：判据=段级relevance）
    AddBatch(batch);
}

// 表2填写壳（★12-13对账刀：栏号字面声明于重载处——Map两表+本pass收下批遍历+cell定位+调父类骨架FillRecipe）
void ForwardPassProcessor::OnFillRecipe()
{
    constexpr uint32_t binCol = BinColOfMeshPass(MESH_FORWARD_PASS);   // 本pass栏号（身份字面声明）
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

RHIGraphicsPipelineRef ForwardPassProcessor::OnCreatePipeline(const DrawPipelineState& pipelineState)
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
    pipelineInfo.blendState.renderTargets[0].enable = false;
    pipelineInfo.colorAttachmentFormats[0]          = EngineContext::Render()->GetHdrColorFormat();
    pipelineInfo.depthStencilAttachmentFormat       = EngineContext::Render()->GetDepthFormat();

    // 非空shader槽逐槽替换
    if(pipelineState.vertexShader)   pipelineInfo.vertexShader   = pipelineState.vertexShader;
    if(pipelineState.geometryShader) pipelineInfo.geometryShader = pipelineState.geometryShader;
    if(pipelineState.fragmentShader) pipelineInfo.fragmentShader = pipelineState.fragmentShader;

    return GraphicsPipelineCache::Get()->Allocate(pipelineInfo).pipeline;
}

void ForwardPass::Init()
{
    meshPassProcessor = std::make_shared<ForwardPassProcessor>(this);
    MeshPass::Init();

    auto backend = EngineContext::RHI();

    vertexShader        = Shader(EngineContext::File()->ShaderPath() + "forward/default.vert.spv", SHADER_FREQUENCY_VERTEX);
    clusterVertexShader = Shader(EngineContext::File()->ShaderPath() + "forward/default_cluster.vert.spv", SHADER_FREQUENCY_VERTEX);
    fragmentShader      = Shader(EngineContext::File()->ShaderPath() + "forward/forward.frag.spv", SHADER_FREQUENCY_FRAGMENT);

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
    pipelineInfo.blendState.renderTargets[0].enable = false;
    pipelineInfo.colorAttachmentFormats[0]      = EngineContext::Render()->GetHdrColorFormat();
    pipelineInfo.depthStencilState              = { COMPARE_FUNCTION_LESS_EQUAL, true, true };
    pipelineInfo.depthStencilAttachmentFormat   = EngineContext::Render()->GetDepthFormat();
    // 预建管线已退役（12-08三桶化）：OnCreatePipeline按基底+逐槽替换现场Allocate（缓存去重），pass不再持默认管线实例
}   

void ForwardPass::Build(RDGBuilder& builder) 
{
    if(IsEnabled())
    {
        RDGTextureHandle outColor = builder.GetTexture("Noisy HDR Color");

        RDGTextureHandle depth = builder.GetTexture("Depth");

        std::string cmdIndex = " [" + std::to_string(MESH_FORWARD_PASS) + "]";   // ★12-15 j退役：[i][0]→[i]（节点名随单例化退化）

        // 2d-5多槽：cluster vert页取数读b110——此前槽未开(实例0)悬空无害，开forward槽前必须补边
        //（Set2Gap实证b110[0] never written=池化垃圾句柄，真读=必崩）
        RDGBufferHandle nanitePages = builder.GetBuffer("Nanite Pages");

        RDGRenderPassHandle pass = builder.CreateRenderPass(GetName())
            .Color(0, outColor, ATTACHMENT_LOAD_OP_LOAD, ATTACHMENT_STORE_OP_STORE, {0.0f, 0.0f, 0.0f, 0.0f})
            .DepthStencil(depth, ATTACHMENT_LOAD_OP_LOAD, ATTACHMENT_STORE_OP_STORE, 1.0f, 0)
            .ReadIndirect(builder.GetBuffer("Mesh Draw Commands" + cmdIndex))
            .ReadIndirect(builder.GetBuffer("Mesh Dgc Meta" + cmdIndex))       // execCount（12-06自DATAS迁独立meta buffer；COMMAND_PREPROCESS读）
            .ReadIndirect(builder.GetBuffer("Clusrter Draw Commands" + cmdIndex))
            .ReadIndirect(builder.GetBuffer("Cluster Dgc Meta" + cmdIndex))         // Execute的sequenceCount源（COMMAND_PREPROCESS读）
            .ReadIndirect(builder.GetBuffer("Cluster Preprocess" + cmdIndex))       // 汇编产物（COMMAND_PREPROCESS读写）
            .RootSignature(rootSignature)
            .Shaders({vertexShader.shader, clusterVertexShader.shader, fragmentShader.shader})
            .Read(2, SET2_BINDING_CLUSTER_DRAW_INFOS_READ, 0, builder.GetBuffer("Clusrter Draw Commands" + cmdIndex), 0, 0)   // 12-13侧表退役：b13同位换绑簇行域（vert读行自由格钥匙）
            .Read(2, SET2_BINDING_NANITE_PAGES, 0, nanitePages)
            .Read(builder.GetTexture("Skybox IBL diffuse"))
            .Read(builder.GetTexture("Skybox IBL specular"))
            .Execute([&](RDGPassContext context) {


                Extent2D windowExtent = EngineContext::Render()->GetWindowsExtent();

                RHICommandListRef command = context.command;
                auto meshExec = meshPassProcessor->GetMeshDgcExecution();
                if(!meshExec) return;   // 本pass无桶=无绘制（描述符绑定硬依赖当前管线layout，整段跳过）

                // layout解析锚：BindDescriptorSet硬依赖当前管线（DGC绘制侧无含义；绑定侧必需）
                command->SetGraphicsPipeline(meshExec->GetInitialPipeline());
                command->SetViewport({0, 0}, {windowExtent.width, windowExtent.height});
                command->SetScissor({0, 0}, {windowExtent.width, windowExtent.height});
                command->SetDepthBias(0.0f, 0.0f, 0.0f);
                command->BindDescriptorSet(EngineContext::RenderResource()->GetPerFrameDescriptorSet(), 0);
                command->BindDescriptorSet(EngineContext::RenderResource()->GetPoolDescriptorSet(), 1);
                command->BindDescriptorSet(context.descriptors[2], 2);

                meshPassProcessor->Draw(command);
            })
            //.OutputRead(depth)  // 后续处理需要读深度
            .Finish();
    }
}
