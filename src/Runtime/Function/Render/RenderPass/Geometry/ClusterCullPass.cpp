#include "ClusterCullPass.h"

#include "Function/Global/EngineContext.h"
#include "Function/Render/RenderSystem/RenderSystem.h"
#include "Function/Render/RenderPass/MeshPass.h"
#include "Function/Render/RenderPass/Geometry/PrimitiveCullPass.h"

#include <bit>
#include <cassert>
#include <cmath>
#include <cstring>

void ClusterCullPass::Init()
{
    auto backend = EngineContext::RHI();

    cullShader = Shader(EngineContext::File()->ShaderPath() + "Geometry/cluster_cull.comp.spv", SHADER_FREQUENCY_COMPUTE);

    RHIRootSignatureInfo rootSignatureInfo = {};
    rootSignatureInfo.AddEntry(EngineContext::RenderResource()->GetPerFrameRootSignature()->GetInfo())
                     .AddEntry(EngineContext::RenderResource()->GetBindlessRootSignature()->GetInfo())
                     .AddEntry(EngineContext::RenderResource()->GetSet2RootSignature()->GetInfo())
                     .AddPushConstant({12, SHADER_FREQUENCY_COMPUTE});   // {instanceCount,viewId,binCol}（LOD刻度迁视图注册表行lodScale=CPU烙定）；★12-15 j退役：slotIndex字段删除
    rootSignature = backend->CreateRootSignature(rootSignatureInfo);

    RHIComputePipelineInfo pipelineInfo = {};
    pipelineInfo.rootSignature = rootSignature;
    pipelineInfo.computeShader = cullShader.shader;
    cullPipeline = backend->CreateComputePipeline(pipelineInfo);
}

void ClusterCullPass::Build(RDGBuilder& builder)
{
    auto naniteManager = EngineContext::Render()->GetNaniteManager();

    // ★刀5：合成派发上界=C层primitiveInstanceCount（票据数CPU基线；GPU侧真值守卫=meta.ticketCount）
    const uint32_t slot = EngineContext::ThreadPool()->ThreadFrameIndex();
    uint32_t primitiveInstanceCount = 0;
    auto primitiveCullPass = std::dynamic_pointer_cast<PrimitiveCullPass>(EngineContext::Render()->GetPasses()[PRIMITIVE_CULL_PASS]);
    if(primitiveCullPass) primitiveInstanceCount = primitiveCullPass->GetPrimitiveInstanceCount(slot);

    auto& passes = EngineContext::Render()->GetMeshPasses();

    // 全局三件套+契约buffer，
    // 消费侧（GBuffer/Depth的vert页取数、各pass的ReadIndirect/GetBuffer）一律GetBuffer接线。
    // buffer未就绪（加载早期）则不建——消费侧GetBuffer得无效句柄，边按RDG惯例跳过（同TLAS禁用形态），
    // 此时无实例无簇绘制，零读取零危害。
    // 本pass=这三个节点的本体生产者，Create语义；
    //  manager stub纪律保证buffer从第0帧非空，null守卫=死代码）
    RDGBufferHandle pages, nodes, attached;
    pages = builder.CreateBuffer("Nanite Pages")
        .Import(naniteManager->GetGlobalPageBuffer(), RESOURCE_STATE_SHADER_RESOURCE)
        .Finish();
    nodes = builder.CreateBuffer("Nanite Hierarchy Nodes")
        .Import(naniteManager->GetHierarchyNodeBuffer(), RESOURCE_STATE_SHADER_RESOURCE)
        .Finish();
    attached = builder.CreateBuffer("Nanite Hierarchy Attached")
        .Import(naniteManager->GetHierarchyAttachedBuffer(), RESOURCE_STATE_SHADER_RESOURCE)
        .Finish();

    // ===== 帧首剔除链刀5：输入台换票据×表1×表2×资产表（b109名单/b113簇名单双退役）=====
    // 资产表（b138）：A行.naniteResourceEntry寻址的持久走树种子（RNM上传期烙死恒定）
    RDGBufferHandle assetTable = builder.GetOrCreateBuffer("Nanite Asset Table")
        .Import(naniteManager->GetAssetTableBuffer(), RESOURCE_STATE_SHADER_RESOURCE)
        .Finish();
    // 两表（RRM持久账本；合成CS同消费口同Import惯例）
    RDGBufferHandle verdictTable = builder.GetOrCreateBuffer("Bin Verdict Table")
        .Import(EngineContext::RenderResource()->GetVerdictTableBuffer(), RESOURCE_STATE_SHADER_RESOURCE)
        .Finish();
    RDGBufferHandle recipeTable = builder.GetOrCreateBuffer("Bin Recipe Table")
        .Import(EngineContext::RenderResource()->GetRecipeTableBuffer(), RESOURCE_STATE_SHADER_RESOURCE)
        .Finish();
    // C层产出（本pass枚举序先于INSTANCE_CULL——GetOrCreateBuffer+Import双声明收敛，
    // RDG按写→读边把C排在本pass前）。★Import稳态契约：同节点多Import方必须声明同一initState
    // （RDGBuilder:354断言）——镜像InstanceCull写者的UA声明；本pass只Read（访问态转移由读边驱动）
    RDGBufferHandle cullTickets = builder.GetOrCreateBuffer("Cull Tickets")
        .Import(primitiveCullPass ? primitiveCullPass->GetTicketBuffer(slot) : nullptr, RESOURCE_STATE_UNORDERED_ACCESS)
        .Finish();
    RDGBufferHandle cullMeta = builder.GetOrCreateBuffer("Cull Meta")
        .Import(primitiveCullPass ? primitiveCullPass->GetMetaBuffer(slot) : nullptr, RESOURCE_STATE_UNORDERED_ACCESS)
        .Finish();
    // 视图注册表（枚举序后于PrimitiveCull——GetOrCreateBuffer+Import双声明收敛同节点；本pass只Read）
    RDGBufferHandle viewRegistry = builder.GetOrCreateBuffer("View Registry")
        .Import(EngineContext::RenderResource()->GetViewRegistryBuffer(slot), RESOURCE_STATE_SHADER_RESOURCE)
        .Finish();

    // ===== 单循环范式（★12-15对齐EmitDraw：每i一趟=节点保育+派发录制，零实例门下沉Execute——
    // 原两循环的"GetBuffer复用勿重复Import"舞蹈与Build级早退一并消失）=====
    // **所有**mesh pass槽的j子遍节点都在此import——消费pass（Depth/GBuffer/Thin/Forward/
    // Shadow）GetBuffer按名查找，未建=句柄无效崩。★刀5：簇命令发射判据=簇段执行器在
    // （RegisterMaterialPipeline簇flavor懒建）——无nanite批的槽零注册=零命令，本pass的traversal节点
    // 对其照建（GPU侧列快筛/mask门=零工作组有效工作）
    // ★刀6：上帧HiZ（簇级遮挡测试输入；PrimitiveCullPass同款"Depth Max"历史金字塔，元素1=上帧）
    RDGTextureHandle depthMax = builder.GetOrCreateTexture("Depth Max")
        .Import(EngineContext::RenderResource()->GetDepthPyramidTexture(1))
        .Finish();

    for(uint32_t i = 0; i < MESH_PASS_TYPE_MAX_CNT; i++)
    {
        if (!passes[i]) continue;
        RHIDgcExecutionRef clusterExec = passes[i]->GetMeshPassProcessor()->GetClusterDgcExecution();
        if (clusterExec)     // preprocess=执行器固有产物（无执行器=无汇编产物，Forward等纯mesh槽缺席）——
        {                    // 消费侧ReadIndirect对无效句柄优雅跳过（RDGBuilder:751守卫）
            builder.GetOrCreateBuffer("Cluster Preprocess [" + std::to_string(i) + "]")
                .Import(clusterExec->GetPreprocessBuffer(), RESOURCE_STATE_INDIRECT_ARGUMENT)
                .Finish();
        }
        // ★期1崩溃修复：stream/meta节点照建（照建注释自证的设计）——全跳(!clusterExec)continue曾让
        // Forward消费侧"Clusrter Draw Commands [2][0]"落空，RDGBuilder:623 Read无UINT64_MAX守卫=
        // access_node越界崩；列快筛（forward列nanite段INVALID）=零行零meta扰动，节点在=无害

        auto passBuild = builder.CreateComputePass(GetName() + " [" + std::to_string(i) + "]")
            .RootSignature(rootSignature)
            .Shaders({ cullShader.shader });

        auto& passDgcBuffers = passes[i]->GetMeshPassProcessor()->GetDgcBuffers();
        if (passDgcBuffers->clusterMetaBuffer.buffer)   // stub纪律恒非空（防御判据保留原形态）
        {
            std::string keepIndex = " [" + std::to_string(i) + "]";

            RDGBufferHandle cmd = builder.CreateBuffer("Clusrter Draw Commands" + keepIndex)
                .Import(passDgcBuffers->clusterStreamBuffer.buffer, RESOURCE_STATE_INDIRECT_ARGUMENT)   // 成员随预算条退役→stream行域（行自描述：钥匙在行32B自由格，12-13侧表退役刀）
                .Finish();

            RDGBufferHandle meta = builder.CreateBuffer("Cluster Dgc Meta" + keepIndex)   // ★12-15词表刀：旧"Cluster Batch Meta"随BATCH根退役（12-06死名案纪律：消费侧四pass GetBuffer同刀迁）
                .Import(passDgcBuffers->clusterMetaBuffer.buffer, RESOURCE_STATE_INDIRECT_ARGUMENT)
                .Finish();

            passBuild
                .Read(2, SET2_BINDING_CULL_TICKETS, 0, cullTickets)
                .Read(2, SET2_BINDING_CULL_META, 0, cullMeta)
                .Read(2, SET2_BINDING_VIEW_REGISTRY, 0, viewRegistry)
                .Read(2, SET2_BINDING_BIN_VERDICT_TABLE, 0, verdictTable)
                .Read(2, SET2_BINDING_BIN_RECIPE_TABLE, 0, recipeTable)
                .Read(2, SET2_BINDING_NANITE_ASSET_TABLE, 0, assetTable)
                .Read(2, SET2_BINDING_NANITE_PAGES, 0, pages)
                .Read(2, SET2_BINDING_NANITE_HIERARCHY_NODES, 0, nodes)
                .Read(2, SET2_BINDING_NANITE_HIERARCHY_ATTACHED, 0, attached)
                .Read(2, SET2_BINDING_HISTORY_DEPTH_PYRAMID, 1, depthMax, VIEW_TYPE_2D, {})   // ★刀6：簇级HZB遮挡（上帧金字塔）
                .ReadWrite(2, SET2_BINDING_CLUSTER_DGC_DRAW_COMMANDS, 0, cmd)
                .ReadWrite(2, SET2_BINDING_CLUSTER_DGC_META, 0, meta);   // count原子累加
        }
        const uint32_t binCol = BinColOfMeshPass(i);

        // ★期2：push 20→16→12B（LOD刻度迁视图注册表行lodScale CPU烙定；j退役=slotIndex字段删除——
        // 期1"元素=pass实例下标j"合同随j轴消亡，set2元素=各pass独立set内恒0）
        passBuild
            .Execute([this, primitiveInstanceCount, binCol](RDGPassContext context){
                // ★刀5：instanceCount=C层primitiveInstanceCount（GPU侧ticketCount真值守卫）+binCol=表1列
                struct { uint32_t instanceCount; uint32_t viewId; uint32_t binCol; } setting = {};
                setting.instanceCount = primitiveInstanceCount;
                setting.viewId = 0;                      // ★期2：消费主视图票据窗（期3=viewGroup(i)真值）
                setting.binCol = binCol;                 // ★12-15四列全等疑点破案：binCol捕获进lambda却从未赋值（恒0=四簇列全读GBuffer栏0
                                                         //   ——fw/sky该零发射却满额+栏0需!bSky/栏3需bSky的数学矛盾全由此起）；mesh侧EmitDraw:92
                                                         //   同机制有赋值故分列正确，簇侧此行缺失=j退役改push时掉落

                RHICommandListRef command = context.command;
                command->SetComputePipeline(cullPipeline);
                command->BindDescriptorSet(EngineContext::RenderResource()->GetPerFrameDescriptorSet(), 0);
                command->BindDescriptorSet(EngineContext::RenderResource()->GetPoolDescriptorSet(), 1);
                command->BindDescriptorSet(context.descriptors[2], 2);
                command->PushConstants(&setting, sizeof(setting), SHADER_FREQUENCY_COMPUTE);
                if (primitiveInstanceCount > 0)              // 零实例=零派发（门下沉Execute，EmitDraw"零票据=零派发"同款）
                    command->Dispatch(uint32_t(std::ceil(primitiveInstanceCount / 64.0)), 1, 1);
            })
            .Finish();
    }
}
