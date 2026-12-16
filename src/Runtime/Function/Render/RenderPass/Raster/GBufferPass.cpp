#include "GBufferPass.h"
#include "Function/Global/EngineContext.h"
#include "Function/Render/RDG/RDGBuilder.h"
#include "Function/Render/RHI/RHIStructs.h"
#include "Function/Render/RenderResource/Material.h"
#include "Function/Render/RenderPass/MeshPass.h"
#include "Function/Render/RenderPass/RenderPass.h"
#include <memory>

// ———— 收集/展开政策自持（12-09位卡刀：基类零路由状态，机器=基类原实现下放，判据=本pass桶）————
void GBufferPassProcessor::OnCollectBatch(const MeshBatch& batch)
{
    if(batch.relevance.bSky) return;       // 刀2排天：sky不进GBuffer（MRT sky区=clear值，SkyPass只写SceneColor）
    if(!batch.relevance.bOpaque) return;   // 延迟主箱=不透明（段级判据12-13）
    AddBatch(batch);
}

void GBufferPassProcessor::OnFillRecipe()
{
    constexpr uint32_t binCol = BinColOfMeshPass(MESH_G_BUFFER_PASS);   // 本pass栏号（身份字面声明）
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

RHIGraphicsPipelineRef GBufferPassProcessor::OnCreatePipeline(const DrawPipelineState& pipelineState)
{
    RHIGraphicsPipelineInfo pipelineInfo = {};

    if(pipelineState.clusterRender) pipelineInfo.vertexShader = pass->clusterVertexShader.shader;   // 基底A：簇（解析器顶点+真三角硬件光栅）
    else                            pipelineInfo.vertexShader = pass->vertexShader.shader;          // 基底B：常规mesh顶点流
    pipelineInfo.geometryShader = nullptr;
    pipelineInfo.fragmentShader = pass->fragmentShader.shader;
    pipelineInfo.primitiveType  = PRIMITIVE_TYPE_TRIANGLE_LIST;
    pipelineInfo.rasterizerState = { pipelineState.fillMode, pipelineState.cullMode, DEPTH_CLIP, 0.0f, 0.0f };
    pipelineInfo.depthStencilState = { pipelineState.depthCompare, pipelineState.depthTest, pipelineState.depthWrite };
    pipelineInfo.rootSignature = pass->rootSignature;
    for(uint32_t i = 0; i < MAX_RENDER_TARGETS; i++) pipelineInfo.blendState.renderTargets[i].enable = false;
    pipelineInfo.colorAttachmentFormats[0]      = FORMAT_R8G8B8A8_UNORM;
    pipelineInfo.colorAttachmentFormats[1]      = FORMAT_R8G8B8A8_UNORM;               // 八面体2×12位拼+specF（位模式用UNORM）
    pipelineInfo.colorAttachmentFormats[2]      = FORMAT_R8G8B8A8_UNORM;             // emission RGBM（rgb=e/max(e,1)，a=log2(max)/10，上界2^10）
    pipelineInfo.colorAttachmentFormats[3]      = FORMAT_R16G16B16A16_SFLOAT;  // 刀A：velocity RGBA16F(z=2.5D MV)
    pipelineInfo.colorAttachmentFormats[4]      = FORMAT_R32_UINT;
    pipelineInfo.colorAttachmentFormats[5]      = FORMAT_R8G8B8A8_UNORM;               // 八面体几何法线+AO
    pipelineInfo.colorAttachmentFormats[6]      = FORMAT_R8G8B8A8_UNORM;               // transparent+specF
    pipelineInfo.depthStencilAttachmentFormat   = EngineContext::Render()->GetDepthFormat();

    // 非空shader槽逐槽替换（12-08）：skybox等自带shader材质自然建出专属管线；全空=纯基底（缓存命中）
    if(pipelineState.vertexShader)   pipelineInfo.vertexShader   = pipelineState.vertexShader;
    if(pipelineState.geometryShader) pipelineInfo.geometryShader = pipelineState.geometryShader;
    if(pipelineState.fragmentShader) pipelineInfo.fragmentShader = pipelineState.fragmentShader;

    return GraphicsPipelineCache::Get()->Allocate(pipelineInfo).pipeline;   // 失败=null→Process跳过该桶
}

// GBufferPassProcessor::OnBuildDrawCommands 重载退役——基类实现已是
// 「mesh段行发射+StampClusterBatch」同构（簇管线顶替在OnCreatePipeline、收集过滤在OnCollectBatch）。
// 基类Process尾部发mesh/簇两条DrawCommand，两阶段Draw()顺序不变式不变
void GBufferPass::Init()
{
    meshPassProcessor = std::make_shared<GBufferPassProcessor>(this);
    MeshPass::Init();

    auto backend = EngineContext::RHI();

    vertexShader        = Shader(EngineContext::File()->ShaderPath() + "gbuffer/default.vert.spv", SHADER_FREQUENCY_VERTEX);
    clusterVertexShader = Shader(EngineContext::File()->ShaderPath() + "gbuffer/default_cluster.vert.spv", SHADER_FREQUENCY_VERTEX);
    fragmentShader      = Shader(EngineContext::File()->ShaderPath() + "gbuffer/gbuffer.frag.spv", SHADER_FREQUENCY_FRAGMENT);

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
    for(uint32_t i = 0; i < MAX_RENDER_TARGETS; i++) pipelineInfo.blendState.renderTargets[i].enable = false;
	pipelineInfo.colorAttachmentFormats[0]      = FORMAT_R8G8B8A8_UNORM;                // diffuse、metallic
    pipelineInfo.colorAttachmentFormats[1]      = FORMAT_R8G8B8A8_UNORM;                // 八面体2×12位拼+specF（位模式用UNORM）
	pipelineInfo.colorAttachmentFormats[2]      = FORMAT_R8G8B8A8_UNORM;                // emission RGBM（rgb=e/max(e,1)，a=log2(max)/10，上界2^10）           // emission（A=IOR）
	pipelineInfo.colorAttachmentFormats[3]      = FORMAT_R16G16B16A16_SFLOAT;  // 刀A：velocity RGBA16F(z=2.5D MV)                 // velocity
    pipelineInfo.colorAttachmentFormats[4]      = FORMAT_R32_UINT;                      // primitiveInstanceID
	pipelineInfo.colorAttachmentFormats[5]      = FORMAT_R8G8B8A8_UNORM;                // 八面体几何法线+AO
	pipelineInfo.colorAttachmentFormats[6]      = FORMAT_R8G8B8A8_UNORM;                // F0+roughness
    pipelineInfo.depthStencilState              = { COMPARE_FUNCTION_LESS_EQUAL, true, true };
    pipelineInfo.depthStencilAttachmentFormat   = EngineContext::Render()->GetDepthFormat();
    // 预建管线已退役（12-08三桶化）：OnCreatePipeline按基底+逐槽替换现场Allocate（缓存去重），pass不再持默认管线实例

    // 管线判废日志已收口到PipelineCache::IsValid（判废源头按分支WARN）——pass侧不再自检
    // （vis.frag varying槽位错案教训：判废必须出声；现由IsValid总日志覆盖）
}

void GBufferPass::Build(RDGBuilder& builder) 
{
    Extent2D extent = EngineContext::Render()->GetWindowsExtent();

    RDGTextureHandle diffuse = builder.CreateTexture("G-Buffer Diffuse/Metallic")
        .Exetent({extent.width, extent.height, 1})
        .Format(FORMAT_R8G8B8A8_UNORM)
        .ArrayLayers(1)
        .MipLevels(1)
        .MemoryUsage(MEMORY_USAGE_GPU_ONLY)
        .AllowReadWrite()
        .AllowRenderTarget()
        .Finish();

    // 持久对稳态声明（帧末位触碰者收敛态，首帧由Import自动按UNDEFINED处理）：
    RDGTextureHandle normal = builder.CreateTexture("G-Buffer Normal/Roughness")
        .Import(EngineContext::RenderResource()->GetNormalTexture())      // 末位=SSSR读
        .Finish();

    RDGTextureHandle emission = builder.CreateTexture("G-Buffer Emission")
        .Exetent({extent.width, extent.height, 1})
        .Format(FORMAT_R8G8B8A8_UNORM)          // RGBM：rgb=e/max(e,1)，a=log2(max)/10
        .ArrayLayers(1)
        .MipLevels(1)
        .MemoryUsage(MEMORY_USAGE_GPU_ONLY)
        .AllowReadWrite()
        .AllowRenderTarget()
        .Finish();

    RDGTextureHandle velocity = builder.CreateTexture("G-Buffer Velocity")
        .Import(EngineContext::RenderResource()->GetVelocityTexture())    // 末位=thin写，NRD读边收敛（需求侧）
        .Finish();

    RDGTextureHandle primitiveInstanceID = builder.CreateTexture("G-Buffer Primitive Instance ID")
        .Import(EngineContext::RenderResource()->GetPrimitiveInstanceIDTexture())    // 末位=thin写，读者边收敛
        .Finish();

    RDGTextureHandle historyPrimitiveInstanceID = builder.CreateTexture("History G-Buffer Primitive Instance ID")
        .Import(EngineContext::RenderResource()->GetPrevPrimitiveInstanceIDTexture()) // copy后全程只读（Reprojection读边收敛）
        .Finish();

    RDGTextureHandle historyNormal = builder.CreateTexture("History G-Buffer Normal/Roughness")
        .Import(EngineContext::RenderResource()->GetPrevNormalTexture())   // copy后由Reprojection读收敛SRV
        .Finish();

    RDGTextureHandle geometricNormal = builder.CreateTexture("G-Buffer Geometric Normal/AO")
        .Exetent({extent.width, extent.height, 1})
        .Format(FORMAT_R8G8B8A8_UNORM)      // 八面体2×12位拼（位模式用UNORM）+AO
        .ArrayLayers(1)
        .MipLevels(1)
        .MemoryUsage(MEMORY_USAGE_GPU_ONLY)
        .AllowReadWrite()
        .AllowRenderTarget()
        .Finish();

    RDGTextureHandle specularF0 = builder.CreateTexture("G-Buffer Specular F0/Roughness")
        .Exetent({extent.width, extent.height, 1})
        .Format(FORMAT_R8G8B8A8_UNORM)
        .ArrayLayers(1)
        .MipLevels(1)
        .MemoryUsage(MEMORY_USAGE_GPU_ONLY)
        .AllowReadWrite()
        .AllowRenderTarget()
        .Finish();

    RDGTextureHandle depth = builder.GetTexture("Depth");

    if(IsEnabled())
    {
        RDGCopyPassHandle copyPass0 = builder.CreateCopyPass(GetName() + " Copy Primitive Instance ID")
            .From(primitiveInstanceID)
            .To(historyPrimitiveInstanceID)
            .Finish();

        RDGCopyPassHandle copyPass1 = builder.CreateCopyPass(GetName() + " Copy Normal")
            .From(normal)
            .To(historyNormal)
            .Finish();

        std::string cmdIndex = " [" + std::to_string(MESH_G_BUFFER_PASS) + "]";   // ★12-15 j退役：[i][0]→[i]（节点名随单例化退化）

        // 2d树遍历：页节点由ClusterCullPass单点创建，此处GetBuffer接线（未就绪帧=无效句柄边跳过，
        // 同期无簇绘制零读取）
        RDGBufferHandle nanitePages = builder.GetBuffer("Nanite Pages");
        RDGBufferHandle clusterCommands = builder.GetBuffer("Clusrter Draw Commands" + cmdIndex);

        RDGRenderPassHandle pass = builder.CreateRenderPass(GetName())
            .Color(0, diffuse, ATTACHMENT_LOAD_OP_CLEAR, ATTACHMENT_STORE_OP_STORE, {0.0f, 0.0f, 0.0f, 0.0f})
            .Color(1, normal, ATTACHMENT_LOAD_OP_CLEAR, ATTACHMENT_STORE_OP_STORE, {0.0f, 0.0f, 0.0f, 0.0f})
            .Color(2, emission, ATTACHMENT_LOAD_OP_CLEAR, ATTACHMENT_STORE_OP_STORE, {0.0f, 0.0f, 0.0f, 0.0f})
            .Color(3, velocity, ATTACHMENT_LOAD_OP_CLEAR, ATTACHMENT_STORE_OP_STORE, {0.0f, 0.0f, 0.0f, 0.0f})
            .Color(4, primitiveInstanceID, ATTACHMENT_LOAD_OP_CLEAR, ATTACHMENT_STORE_OP_STORE, {0.0f, 0.0f, 0.0f, 0.0f})
            .Color(5, geometricNormal, ATTACHMENT_LOAD_OP_CLEAR, ATTACHMENT_STORE_OP_STORE, {0.0f, 0.0f, 136.0f / 255.0f, 1.0f})   //八面体编码后的+z（kk=2048→B=0x88），AO=1（无遮挡）
            .Color(6, specularF0, ATTACHMENT_LOAD_OP_CLEAR, ATTACHMENT_STORE_OP_STORE, {0.04f, 0.04f, 0.04f, 1.0f})
            .DepthStencil(depth, ATTACHMENT_LOAD_OP_LOAD, ATTACHMENT_STORE_OP_STORE, 1.0f, 0)
            .ReadIndirect(builder.GetBuffer("Mesh Draw Commands" + cmdIndex))
            .ReadIndirect(builder.GetBuffer("Mesh Dgc Meta" + cmdIndex))       // execCount（12-06自DATAS迁独立meta buffer；COMMAND_PREPROCESS读）
            .ReadIndirect(clusterCommands)
            .ReadIndirect(builder.GetBuffer("Cluster Dgc Meta" + cmdIndex))         // Execute的sequenceCount源（COMMAND_PREPROCESS读）
            .ReadIndirect(builder.GetBuffer("Cluster Preprocess" + cmdIndex))       // 汇编产物（COMMAND_PREPROCESS读写）
            .RootSignature(rootSignature)     // 带根签名才会为下方set1声明生成池化描述符
            .Shaders({vertexShader.shader, clusterVertexShader.shader, fragmentShader.shader})     // S5-C：聚合补声明（检测锚=引用shader使用面vs实际边）；UE对齐刀：簇段改真三角光栅（cluster vert同域set2绑定）
            .Read(2, SET2_BINDING_CLUSTER_DRAW_INFOS_READ, 0, builder.GetBuffer("Clusrter Draw Commands" + cmdIndex), 0, 0)   // 12-13侧表退役：b13同位换绑簇行域（vert读行自由格钥匙）
            .Read(2, SET2_BINDING_NANITE_PAGES, 0, nanitePages)
            .Read(2, SET2_BINDING_BIN_VERDICT_TABLE, 0, builder.GetBuffer("Bin Verdict Table"))    // ★段轴正位收官刀：vert三角形级材质解析消费（SSSR:118先例）
            .Read(2, SET2_BINDING_BIN_RECIPE_TABLE, 0, builder.GetBuffer("Bin Recipe Table"))
            .Execute([&](RDGPassContext context) {

                Extent2D windowExtent = EngineContext::Render()->GetWindowsExtent();

                RHICommandListRef command = context.command;
                auto meshExec = meshPassProcessor->GetMeshDgcExecution();
                if(!meshExec) return;   // 本pass无桶=无绘制（描述符绑定硬依赖当前管线layout，整段跳过）

                // layout解析锚：BindDescriptorSet硬依赖当前管线（DGC绘制侧无含义——真管线EXECUTION_SET逐行取；绑定侧必需）
                command->SetGraphicsPipeline(meshExec->GetInitialPipeline());
                command->SetViewport({0, 0}, {windowExtent.width, windowExtent.height});
                command->SetScissor({0, 0}, {windowExtent.width, windowExtent.height});
                command->SetDepthBias(0.0f, 0.0f, 0.0f);
                command->BindDescriptorSet(EngineContext::RenderResource()->GetPerFrameDescriptorSet(), 0);
                command->BindDescriptorSet(EngineContext::RenderResource()->GetPoolDescriptorSet(), 1);
                command->BindDescriptorSet(context.descriptors[2], 2);

                // 这里吃掉Commands，所以gl_InstanceIndex = primitiveInstanceID
                // 簇绘制已入命令流（基础命令={clusterPipeline, 区间0}），Draw()两阶段第二遍在此录制
                meshPassProcessor->Draw(command);
            })
            .Finish();
    }
}
