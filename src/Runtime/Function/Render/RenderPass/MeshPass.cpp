#include "MeshPass.h"
#include "Core/Log/Log.h"
#include "Function/Global/EngineContext.h"
#include "Function/Render/RHI/RHIStructs.h"
#include "Function/Render/RHI/VulkanRHI/VulkanUtil.h"    // Backend宏（OnCreatePipeline侧资源转换用）
#include "Function/Render/RHI/VulkanRHI/VulkanRHI.h"
#include "Function/Render/RenderResource/PipelineCache.h"
#include "Function/Render/RenderResource/RenderStructs.h"
#include "Function/Render/RenderSystem/RenderMeshManager.h"   // 表2填表段：verdict记录/两表Map（12-13对账刀填写权归pass）
#include <cassert>
#include <cstdint>
#include <map>
#include <unordered_set>
#include <vector>
#include <algorithm>    // std::find（合并账本去重编址）

// ————— DGC段文法布局=数据—————
// mesh段：64B行=[EXECUTION_SET@0][PUSH_CONSTANT@4(16B钥匙)][INDEX_BUFFER@24
// （官方VkBindIndexBufferIndirectCommandEXT=addr8+size u32+indexType u32）][DRAW_INDEXED@40]
static const RHIDgcToken MESH_DGC_TOKENS[] = {
    {RHI_DGC_TOKEN_EXECUTION_SET,   0, 0,  0, SHADER_FREQUENCY_VERTEX | SHADER_FREQUENCY_FRAGMENT},
    {RHI_DGC_TOKEN_PUSH_CONSTANT,   4, 0, 16, SHADER_FREQUENCY_VERTEX},
    {RHI_DGC_TOKEN_INDEX_BUFFER,   24, 0,  0, 0},
    {RHI_DGC_TOKEN_DRAW_INDEXED,   40, 0,  0, 0},
};
// 簇段：32B行=[EXECUTION_SET@0][DRAW@8]
static const RHIDgcToken CLUSTER_DGC_TOKENS[] = {
    {RHI_DGC_TOKEN_EXECUTION_SET,   0, 0,  0, SHADER_FREQUENCY_VERTEX | SHADER_FREQUENCY_FRAGMENT},
    {RHI_DGC_TOKEN_DRAW,            8, 0,  0, 0},
};

const std::shared_ptr<MeshPassDgcBuffers>& MeshPassProcessor::GetDgcBuffers()
{
    return dgcBuffers[EngineContext::ThreadPool()->ThreadFrameIndex()];
}

RHIDgcExecutionRef MeshPassProcessor::GetClusterDgcExecution()
{
    return clusterDgcExecutions[EngineContext::ThreadPool()->ThreadFrameIndex()];
}

RHIDgcExecutionRef MeshPassProcessor::GetMeshDgcExecution()
{
    return meshDgcExecutions[EngineContext::ThreadPool()->ThreadFrameIndex()];
}

void MeshPassProcessor::AddDrawCommand(const DrawCommand& drawCommand)
{
    // 按帧槽落账：命令本体一份，buffer钥匙=本帧槽（★12-15 j维退役：原逐j扇出随之消亡）。
    // preprocess来源=本帧槽执行器（每实例恰一块；本段无执行器的pass该段range=0，命令不会被发）
    const uint32_t frameIdx = EngineContext::ThreadPool()->ThreadFrameIndex();

    RHIDgcExecutionRef meshRes = meshDgcExecutions[frameIdx];
    RHIDgcExecutionRef clusterRes = clusterDgcExecutions[frameIdx];

    DrawCommand command = drawCommand;
    command.meshDgcStreamBuffer = dgcBuffers[frameIdx]->meshStreamBuffer.buffer;
    command.meshDgcMetaBuffer = dgcBuffers[frameIdx]->meshMetaBuffer.buffer;
    command.meshDgcPreprocessBuffer = meshRes ? meshRes->GetPreprocessBuffer() : nullptr;
    command.clusterDgcStreamBuffer = dgcBuffers[frameIdx]->clusterStreamBuffer.buffer;
    command.clusterDgcMetaBuffer = dgcBuffers[frameIdx]->clusterMetaBuffer.buffer;
    command.clusterDgcPreprocessBuffer = clusterRes ? clusterRes->GetPreprocessBuffer() : nullptr;
    drawCommands[frameIdx].emplace_back(command);
}

void MeshPassProcessor::Init()
{
    for(auto& dgcBuffers : dgcBuffers)
    {
        dgcBuffers = std::make_shared<MeshPassDgcBuffers>();
    }
}

void MeshPassProcessor::Process(const std::vector<MeshBatch>& drawBatches)
{
    ENGINE_TIME_SCOPE(MeshPassProcessor::Process);

    batches.clear();
    drawCommands[EngineContext::ThreadPool()->ThreadFrameIndex()].clear();
    slotClusterBudgetTotal = 0;                 // ★档位看门狗源复位（ΣclusterSize 本帧重累计）

    for(auto& batch : drawBatches)
    {
        OnCollectBatch(batch);
    }

    // ===== 表2配方填写（★12-13对账刀：填写权归pass——OnFillRecipe父类固定骨架，binCol=子类构造声明身份）=====
    OnFillRecipe();

    // ★档位看门狗源累加（ΣclusterSize=GPU写行数理论上限）——12-13段级收集刀：批=A×段，同摆放N段批
    // 会N倍重复累计→按primitiveID首见去重（每摆放恰一次；簇数=GetNaniteClusterRefCount摆放级）
    {
        std::unordered_set<uint32_t> seenNanite;
        for(auto& batch : batches)
            if(batch.flattenModel && batch.flattenModel->IsNanite() && seenNanite.insert(batch.primitiveID).second)
                slotClusterBudgetTotal += batch.flattenModel->GetNaniteClusterRefCount();
    }

    const uint32_t frameIdx = EngineContext::ThreadPool()->ThreadFrameIndex();
    // 唯一mesh DrawCommand（行域=[0,MAX_DGC_MESH_SEQUENCE_CAP)——实际执行行数=设备侧execCount治理
    // （合成CS atomicAdd）；执行器=本帧槽实例（懒建于循环2首个caseA注册）；
    // pipeline=initial管线仅预绑保底，真管线=EXECUTION_SET逐行取）
    if (meshDgcExecutions[frameIdx])
    {
        DrawCommand drawCommand = {
            .pipeline = meshDgcExecutions[frameIdx]->GetInitialPipeline(),
            .meshDgcExecution = meshDgcExecutions[frameIdx],
        };
        AddDrawCommand(drawCommand);
    }

    // 唯一簇DrawCommand（行域=压档口径[0,MAX_DGC_SEQUENCE_CAP)——实际执行行数=设备侧
    // execCount治理；pipeline=initial管线仅预绑保底——真管线由EXECUTION_SET token逐行取）
    // ★刀5：判据=簇段执行器在（懒建于循环2首个nanite簇管线注册）——旧"名单非空"判据随
    // 名单退役；无nanite批的pass零注册=零命令=零traversal消费（旧零工作组派发节点消亡）
    if (clusterDgcExecutions[frameIdx])
    {
        DrawCommand drawCommand = {
            .pipeline = clusterDgcExecutions[frameIdx]->GetInitialPipeline(),
            .clusterDgcExecution = clusterDgcExecutions[frameIdx],
        };
        AddDrawCommand(drawCommand);
    }



    // ★12-15闪烁暴振修复：只清当前帧槽——j退役压平数组后"for(auto&)"误遍历全FIF槽
    // （旧形态GetDgcBuffers()=当前帧槽multiPass vector恰安全），清零落在在飞帧
    // 遍历原子累加中间=count中途截断=深度prepass缺块=gbuffer深度测试随机拒片=模型闪烁
    CommitDrawCommands(dgcBuffers[frameIdx]);
}

void MeshPassProcessor::CommitDrawCommands(const std::shared_ptr<MeshPassDgcBuffers>& buffers)
{
    // ★刀4：mesh输入台上传退役——execCount清零保留（合成CS atomicAdd底座）
    // （合成派发上界=C层primitiveInstanceCount；processSize/drawSize等死位已收编_reserved扩充池12-14）；行侧饱和门=合成shader slot<CAP（扩CAP两处同改）
    // ★刀5：名单上传退役——traversal直吃C层票据，簇meta的count/execCount清零底座保留
    MeshDgcMeta meshMeta = {};           // execCount=0（GPU原子域每帧重播种）
    buffers->meshMetaBuffer.SetData(meshMeta);   // 引用版单参=clusterMetaBuffer同形态（两侧同构）

    // 槽级count/execCount清零（traversal原子累加的底座）。
    // stream行本身零CPU/GPU清零：紧凑槽[0,execCount)本帧全覆盖，count外槽位不被Execute执行
    ClusterDgcMeta clusterMeta = {};
    buffers->clusterMetaBuffer.SetData(clusterMeta);

    // ΣclusterSize=GPU写"行"数的收集侧理论上限。超档时traversal饱和门
    // 丢簇（视觉弹层），execCount封顶≤MAX_DGC_SEQUENCE_CAP无越界风险；持续超档=场景规模越过合同档位，
    // 扩MAX_DGC_SEQUENCE_CAP（Definations.h + include/defines.glsl 两处同改）
    if (slotClusterBudgetTotal > MAX_DGC_SEQUENCE_CAP)
        printf("[DGC-1] WARN slotClusterBudget=%u > CAP=%u —— GPU写'行'可能超档，饱和门将丢簇（视觉弹层）\n",
            slotClusterBudgetTotal, (uint32_t)MAX_DGC_SEQUENCE_CAP);
}

void MeshPassProcessor::Draw(RHICommandListRef command)
{
    auto& commands = drawCommands[EngineContext::ThreadPool()->ThreadFrameIndex()];

    for(auto& drawCommand : commands)
    {
        const bool isMesh = drawCommand.meshDgcExecution != nullptr;   // mesh/cluster互斥=发射侧各填各的
        if(!isMesh && !drawCommand.clusterDgcExecution) continue;      // dgc存在=唯一守卫（与Process发射侧同判据）
        
        command->SetGraphicsPipeline(drawCommand.pipeline);
        RHIGeneratedCommandsInfoEXT gen = {};
        gen.streamBuffer             = isMesh ? drawCommand.meshDgcStreamBuffer      : drawCommand.clusterDgcStreamBuffer;
        gen.streamSize               = isMesh ? MAX_DGC_MESH_SEQUENCE_CAP * sizeof(MeshDgcDrawRow)     : MAX_DGC_SEQUENCE_CAP * sizeof(ClusterDgcDrawRow);
        gen.sequenceCountBuffer      = isMesh ? drawCommand.meshDgcMetaBuffer        : drawCommand.clusterDgcMetaBuffer;
        gen.sequenceCountOffset      = isMesh ? offsetof(MeshDgcMeta, execCount)     : offsetof(ClusterDgcMeta, execCount);
        gen.resource                 = isMesh ? drawCommand.meshDgcExecution              : drawCommand.clusterDgcExecution;
        gen.preprocess               = isMesh ? drawCommand.meshDgcPreprocessBuffer  : drawCommand.clusterDgcPreprocessBuffer;
        command->ExecuteGeneratedCommandsEXT(gen);
    }
}

void MeshPassProcessor::OnCollectBatch(const MeshBatch& batch)
{
}

void MeshPassProcessor::OnFillRecipe()
{
}

void MeshPassProcessor::FillRecipe(BinRecipe& r, const MeshBatch& batch)
{
    const ModelRef& model = batch.flattenModel;
    const bool isNanite = model->IsNanite();
    const MaterialRef& material = batch.material;

    r.execSet = material ? RegisterMaterialPipeline(material, isNanite) : 0;    // 行@0执行集（本pass管线族注册）
    r.materialID = material ? material->GetMaterialID() : 0;
    auto vb = model->GetVertexBuffer();
    r.vertexID = vb ? vb->vertexID : 0;
    auto ibHolder = model->GetIndexBuffer();
    r.indexID = ibHolder ? ibHolder->indexID : 0;
    RHIBufferRef ib = ibHolder ? ibHolder->buffer : nullptr;
    r.ibAddr = ib ? ib->GetAddress() : 0;               // 整IB设备地址（EmitSectionEntry同款口径）
    r.ibSize = ib ? (uint32_t)ib->GetInfo().size : 0;
    r.indexType = ib ? 1u : 0u;                         // VK_INDEX_TYPE_UINT32（emit_draw.comp同款）
    r.indexCount = model->Section(batch.sectionIndex).triangleCount * 3;
    r.firstIndex = model->Section(batch.sectionIndex).firstIndex;
    r.vertexOffset = 0;                                 // 现行口径
}

DrawPipelineState MeshPassProcessor::buildPipelineState(const MaterialRef& material, bool clusterRender)
{
    DrawPipelineState pipelineState = {};
    pipelineState.renderQueue       = material->RenderQueue();
    pipelineState.cullMode          = material->CullMode();
    pipelineState.fillMode          = material->GetFillMode();
    pipelineState.depthCompare      = COMPARE_FUNCTION_LESS_EQUAL;
    pipelineState.depthTest         = true;
    pipelineState.depthWrite        = material->BlendMode() != BLEND_Translucent;   // 桶定死：TR桶不写深，其余写（skybox=OP桶写远平面深度1.0-ε=16处>0.99999f阈值契约值）
    pipelineState.vertexShader      = material->GetVertexShader() ? material->GetVertexShader()->shader : nullptr;
    pipelineState.geometryShader    = material->GetGeometryShader() ? material->GetGeometryShader()->shader : nullptr;
    pipelineState.fragmentShader    = material->GetFragmentShader() ? material->GetFragmentShader()->shader : nullptr;
    pipelineState.clusterRender     = clusterRender;
    pipelineState.meshRender        = !clusterRender;
    return pipelineState;
}

RHIGraphicsPipelineRef MeshPassProcessor::OnCreatePipeline(const DrawPipelineState& pipelineState)
{
    RHIGraphicsPipelineInfo pipelineInfo    = {};
    pipelineInfo.vertexShader               = pipelineState.vertexShader;
    pipelineInfo.geometryShader             = pipelineState.geometryShader;
    pipelineInfo.fragmentShader             = pipelineState.fragmentShader;
    pipelineInfo.primitiveType              = PRIMITIVE_TYPE_TRIANGLE_LIST;
    pipelineInfo.rasterizerState            = { pipelineState.fillMode, pipelineState.cullMode, DEPTH_CLIP, 0.0f, 0.0f };
    pipelineInfo.depthStencilState          = { pipelineState.depthCompare, pipelineState.depthTest, pipelineState.depthWrite };

    // 需要各个mesh pass 重载，提供根签名和帧缓冲信息
    // pipelineInfo.rootSignature                   = rootSignature;
    // for(uint32_t i = 0; i < 4; i++) pipelineInfo.blendState.renderTargets[i].enable = false;
    // pipelineInfo.colorAttachmentFormats[0]      = FORMAT_R8G8B8A8_UNORM;
    // pipelineInfo.colorAttachmentFormats[1]      = FORMAT_R8G8B8A8_UNORM;
    // pipelineInfo.colorAttachmentFormats[2]      = FORMAT_R8G8B8A8_UNORM;
    // pipelineInfo.colorAttachmentFormats[3]      = FORMAT_R16G16B16A16_SFLOAT;                                               
    // pipelineInfo.depthStencilAttachmentFormat   = EngineContext::Render()->GetDepthFormat();

    return GraphicsPipelineCache::Get()->Allocate(pipelineInfo).pipeline;   // 构建可能失败返回空，则后续处理将放弃该pipelineState的绘制
}

// 去重编址在Process循环（账本查询定位），本函数只管注册副作用
// ——按帧槽懒建段执行器（RHIDgcExecution一体构造：文法+执行集+preprocess）+无条件调UpdatePipeline
//（write-once在资源内部）。槽位分配一次永不改写（append-only=在飞帧读旧下标安全）；mesh行@0与簇
// 名单cmd域共用同一编号（含洞无害——各Execute只引用自己段写过的槽）。执行集保留两物理对象
//（mesh/cluster管线静态状态可能异族，混一簿踩UpdateIndirectExecutionSet静态状态一致性VUID）
void MeshPassProcessor::RegisterPipeline(uint32_t pipelineIndex, RHIGraphicsPipelineRef pipeline, bool needMesh, bool needCluster)
{
    const uint32_t frameIdx = EngineContext::ThreadPool()->ThreadFrameIndex();
    if (needMesh && !meshDgcExecutions[frameIdx])
    {
        RHIDgcExecutionInfo info = {};
        info.initialPipeline  = pipeline;                    // 创建当事人（文法layout+执行集initial+预绑保底）
        info.capacity         = MAX_PER_PASS_PIPELINE_STATE_COUNT;
        info.maxSequenceCount = MAX_DGC_MESH_SEQUENCE_CAP;
        info.maxDrawCount     = 1;
        info.streamStride     = sizeof(MeshDgcDrawRow);   // 64B
        info.tokenCount       = 4;
        for (uint32_t i = 0; i < 4; i++) info.tokens[i] = MESH_DGC_TOKENS[i];
        meshDgcExecutions[frameIdx] = EngineContext::RHI()->CreateDgcExecution(info);
    }
    if (needCluster && !clusterDgcExecutions[frameIdx])
    {
        RHIDgcExecutionInfo info = {};
        info.initialPipeline  = pipeline;
        info.capacity         = MAX_PER_PASS_PIPELINE_STATE_COUNT;
        info.maxSequenceCount = MAX_DGC_SEQUENCE_CAP;
        info.maxDrawCount     = 1;
        info.streamStride     = sizeof(ClusterDgcDrawRow);   // 32B
        info.tokenCount       = 2;
        for (uint32_t i = 0; i < 2; i++) info.tokens[i] = CLUSTER_DGC_TOKENS[i];
        clusterDgcExecutions[frameIdx] = EngineContext::RHI()->CreateDgcExecution(info);
    }

    if (needMesh)    meshDgcExecutions[frameIdx]->UpdatePipeline(pipelineIndex, pipeline);       // write-once内部
    if (needCluster) clusterDgcExecutions[frameIdx]->UpdatePipeline(pipelineIndex, pipeline);
}

// 帧首剔除链刀4+12-12统一刀：循环2按列注册caseA材质管线（配方execSet来源）——管线族=子类OnCreatePipeline
// （buildPipelineState(material,clusterRender)的段级管线状态；clusterRender=true基底=簇vert）；
// dgcPipelines去重编址=Process循环同款；执行器目标按flavor翻（执行器存在即本pass有对应段事务=DrawCommand发射守卫）
uint32_t MeshPassProcessor::RegisterMaterialPipeline(const MaterialRef& material, bool clusterRender)
{
    const uint64_t mapKey = (uint64_t)material->GetMaterialID() << 1 | clusterRender;    // 复合键：同材质mesh/簇双身份分账
    auto mit = materialPipelineMap.find(mapKey);
    uint32_t pipelineIndex = 0;
    RHIGraphicsPipelineRef pipeline;

    if(mit != materialPipelineMap.end())
    {
        pipelineIndex = mit->second;
        pipeline = dgcPipelines[pipelineIndex];
    }
    else
    {
        DrawPipelineState pipelineState = buildPipelineState(material, clusterRender);
        pipeline = OnCreatePipeline(pipelineState);
        if(!pipeline) return 0;                             // 构建失败=Process循环同款放弃（桶不存在=零绘制）

        auto pit = std::find(dgcPipelines.begin(), dgcPipelines.end(), pipeline);
        if(pit == dgcPipelines.end())
        {
            pipelineIndex = (uint32_t)dgcPipelines.size();
            assert(pipelineIndex < MAX_PER_PASS_PIPELINE_STATE_COUNT);      // ≤64恰执行集容量+位图位宽
            dgcPipelines.push_back(pipeline);
        }
        else
            pipelineIndex = (uint32_t)(pit - dgcPipelines.begin());

        materialPipelineMap[mapKey] = pipelineIndex;
    }

    RegisterPipeline(pipelineIndex, pipeline, !clusterRender, clusterRender);
    return pipelineIndex;
}

