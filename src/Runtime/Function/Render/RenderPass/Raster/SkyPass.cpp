#include "SkyPass.h"
#include "Function/Global/EngineContext.h"
#include "Function/Render/RDG/RDGBuilder.h"
#include "Function/Render/RHI/RHIStructs.h"
#include "Function/Render/RenderResource/Material.h"
#include "Function/Render/RenderPass/MeshPass.h"
#include "Function/Render/RenderPass/RenderPass.h"
#include <memory>

// ———— 收集/展开政策自持（12-09刀2天空立户：判据=bSky支线位，机器=GBuffer原实现下放）————

void SkyPassProcessor::OnCollectBatch(const MeshBatch& batch)
{
    if(!batch.relevance.bSky) return;   // 天空专属=bSky支线位（段级判据12-13）
    AddBatch(batch);
}

// 表2填写壳（★12-13对账刀：栏号字面声明于重载处——Map两表+本pass收下批遍历+cell定位+调父类骨架FillRecipe）
void SkyPassProcessor::OnFillRecipe()
{
    constexpr uint32_t binCol = BinColOfMeshPass(MESH_SKY_PASS);   // 本pass栏号（身份字面声明）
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

// ★刀4/5退役：OnBuildDrawInfo槽位消亡（skybox=纯caseA；行来源=合成CS，管线注册=循环2）

RHIGraphicsPipelineRef SkyPassProcessor::OnCreatePipeline(const DrawPipelineState& pipelineState)
{
    RHIGraphicsPipelineInfo pipelineInfo = {};

    // 基底=skybox档案shader（材质shader槽与其相同=槽替换无操作，保留机制统一性）
    pipelineInfo.vertexShader   = pass->vertexShader.shader;
    pipelineInfo.geometryShader = nullptr;
    pipelineInfo.fragmentShader = pass->fragmentShader.shader;
    pipelineInfo.primitiveType  = PRIMITIVE_TYPE_TRIANGLE_LIST;
    pipelineInfo.rasterizerState = { pipelineState.fillMode, pipelineState.cullMode, DEPTH_CLIP, 0.0f, 0.0f };
    pipelineInfo.depthStencilState = { pipelineState.depthCompare, pipelineState.depthTest, pipelineState.depthWrite };
    pipelineInfo.rootSignature = pass->rootSignature;
    for(uint32_t i = 0; i < MAX_RENDER_TARGETS; i++) pipelineInfo.blendState.renderTargets[i].enable = false;
    // 附件域=GBuffer全七张克隆（emission直通光照路径保持不变；附件/纹理流程转正=后续重建项）
    pipelineInfo.colorAttachmentFormats[0]      = FORMAT_R8G8B8A8_UNORM;                // diffuse、metallic
    pipelineInfo.colorAttachmentFormats[1]      = FORMAT_R8G8B8A8_UNORM;               // 八面体2×12位拼+specF
    pipelineInfo.colorAttachmentFormats[2]      = FORMAT_R8G8B8A8_UNORM;               // emission RGBM
    pipelineInfo.colorAttachmentFormats[3]      = FORMAT_R16G16B16A16_SFLOAT;          // velocity RGBA16F
    pipelineInfo.colorAttachmentFormats[4]      = FORMAT_R32_UINT;                     // primitiveInstanceID
    pipelineInfo.colorAttachmentFormats[5]      = FORMAT_R8G8B8A8_UNORM;               // 八面体几何法线+AO
    pipelineInfo.colorAttachmentFormats[6]      = FORMAT_R8G8B8A8_UNORM;               // F0+roughness
    pipelineInfo.depthStencilAttachmentFormat   = EngineContext::Render()->GetDepthFormat();

    // 非空shader槽逐槽替换（机制统一保留：skybox材质shader与本pass基底相同=无操作）
    if(pipelineState.vertexShader)   pipelineInfo.vertexShader   = pipelineState.vertexShader;
    if(pipelineState.geometryShader) pipelineInfo.geometryShader = pipelineState.geometryShader;
    if(pipelineState.fragmentShader) pipelineInfo.fragmentShader = pipelineState.fragmentShader;

    return GraphicsPipelineCache::Get()->Allocate(pipelineInfo).pipeline;   // 失败=null→Process跳过该桶
}

void SkyPass::Init()
{
    meshPassProcessor = std::make_shared<SkyPassProcessor>(this);
    MeshPass::Init();

    auto backend = EngineContext::RHI();

    vertexShader        = Shader(EngineContext::File()->ShaderPath() + "forward/skybox.vert.spv", SHADER_FREQUENCY_VERTEX);
    fragmentShader      = Shader(EngineContext::File()->ShaderPath() + "forward/skybox.frag.spv", SHADER_FREQUENCY_FRAGMENT);

    RHIRootSignatureInfo rootSignatureInfo = {};
    rootSignatureInfo.AddEntry(EngineContext::RenderResource()->GetPerFrameRootSignature()->GetInfo())
                     .AddEntry(EngineContext::RenderResource()->GetBindlessRootSignature()->GetInfo())
                     .AddEntry(EngineContext::RenderResource()->GetSet2RootSignature()->GetInfo());
    rootSignatureInfo.AddPushConstant({ 16, SHADER_FREQUENCY_VERTEX });     // v2摊平mesh段模型级钥匙{vertexID,indexID,primitiveInstanceID,pad}
    rootSignature = backend->CreateRootSignature(rootSignatureInfo);
}

void SkyPass::Build(RDGBuilder& builder)
{
    // 附件域=GBuffer全七张（GBuffer已声明，本pass按名续接=同一图资源）；色附件全LOAD/S续写，深度LOAD/S
    RDGTextureHandle diffuse         = builder.GetTexture("G-Buffer Diffuse/Metallic");
    RDGTextureHandle normal          = builder.GetTexture("G-Buffer Normal/Roughness");
    RDGTextureHandle emission        = builder.GetTexture("G-Buffer Emission");
    RDGTextureHandle velocity        = builder.GetTexture("G-Buffer Velocity");
    RDGTextureHandle primitiveInstanceID        = builder.GetTexture("G-Buffer Primitive Instance ID");
    RDGTextureHandle geometricNormal = builder.GetTexture("G-Buffer Geometric Normal/AO");
    RDGTextureHandle specularF0      = builder.GetTexture("G-Buffer Specular F0/Roughness");
    RDGTextureHandle depth           = builder.GetTexture("Depth");

    if(IsEnabled())
    {
        std::string cmdIndex = " [" + std::to_string(MESH_SKY_PASS) + "]";   // ★12-15 j退役：[i][0]→[i]（节点名随单例化退化）

        RDGRenderPassHandle pass = builder.CreateRenderPass(GetName())
            .Color(0, diffuse,         ATTACHMENT_LOAD_OP_LOAD, ATTACHMENT_STORE_OP_STORE, {0.0f, 0.0f, 0.0f, 0.0f})
            .Color(1, normal,          ATTACHMENT_LOAD_OP_LOAD, ATTACHMENT_STORE_OP_STORE, {0.0f, 0.0f, 0.0f, 0.0f})
            .Color(2, emission,        ATTACHMENT_LOAD_OP_LOAD, ATTACHMENT_STORE_OP_STORE, {0.0f, 0.0f, 0.0f, 0.0f})
            .Color(3, velocity,        ATTACHMENT_LOAD_OP_LOAD, ATTACHMENT_STORE_OP_STORE, {0.0f, 0.0f, 0.0f, 0.0f})
            .Color(4, primitiveInstanceID,        ATTACHMENT_LOAD_OP_LOAD, ATTACHMENT_STORE_OP_STORE, {0.0f, 0.0f, 0.0f, 0.0f})
            .Color(5, geometricNormal, ATTACHMENT_LOAD_OP_LOAD, ATTACHMENT_STORE_OP_STORE, {0.0f, 0.0f, 0.0f, 0.0f})
            .Color(6, specularF0,      ATTACHMENT_LOAD_OP_LOAD, ATTACHMENT_STORE_OP_STORE, {0.0f, 0.0f, 0.0f, 0.0f})
            .DepthStencil(depth, ATTACHMENT_LOAD_OP_LOAD, ATTACHMENT_STORE_OP_STORE, 1.0f, 0)
            .ReadIndirect(builder.GetBuffer("Mesh Draw Commands" + cmdIndex))
            .ReadIndirect(builder.GetBuffer("Mesh Dgc Meta" + cmdIndex))       // execCount（COMMAND_PREPROCESS读）
            .RootSignature(rootSignature)
            .Shaders({vertexShader.shader, fragmentShader.shader})
            .Execute([&](RDGPassContext context) {

                Extent2D windowExtent = EngineContext::Render()->GetWindowsExtent();

                RHICommandListRef command = context.command;
                auto meshExec = meshPassProcessor->GetMeshDgcExecution();
                if(!meshExec) return;   // 本pass无桶=无绘制（描述符绑定硬依赖当前管线layout，整段跳过）

                // layout解析锚：BindDescriptorSet硬依赖当前管线（DGC绘制侧无含义——真管线EXECUTION_SET逐行取）
                command->SetGraphicsPipeline(meshExec->GetInitialPipeline());
                command->SetViewport({0, 0}, {windowExtent.width, windowExtent.height});
                command->SetScissor({0, 0}, {windowExtent.width, windowExtent.height});
                command->SetDepthBias(0.0f, 0.0f, 0.0f);
                command->BindDescriptorSet(EngineContext::RenderResource()->GetPerFrameDescriptorSet(), 0);
                command->BindDescriptorSet(EngineContext::RenderResource()->GetPoolDescriptorSet(), 1);
                // set2不绑：sky=case A纯mesh段（skybox shader零set2访问，簇绑定/边=多余——S5-C校验曾拒）

                meshPassProcessor->Draw(command);
            })
            .Finish();
    }
}
