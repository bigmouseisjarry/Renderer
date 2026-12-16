#include "RenderMeshManager.h"
#include "Function/Framework/Component/InstancedMeshComponent.h"
#include "Function/Framework/Component/MeshRendererComponent.h"
#include "Function/Global/Definations.h"
#include "Function/Global/EngineContext.h"
#include "Function/Render/RenderPass/Geometry/EmitDrawPass.h"
#include "Function/Render/RenderPass/Geometry/PrimitiveCullPass.h"
#include "Function/Render/RenderResource/Material.h"
#include "Function/Render/RenderResource/Model.h"
#include "Function/Render/RenderResource/RenderNaniteManager.h"
#include "Function/Render/RenderResource/RenderResourceManager.h"
#include "RenderRayTraceManager.h"
#include "RenderSystem.h"

#include <unordered_map>
#include <unordered_set>


void RenderMeshManager::Init()
{
    // 光栅域无全局资产需在此创建（光追TLAS见RenderRayTraceManager::Init）。
    // 实例层归位（12-05，时称OBJECTS）：B账本自此持账。b1描述符回注必须延迟到此处——RenderSystem::Init序：
    // RRM::Init(EngineContext期)先于本Init。
    // （★刀5：实例表/覆盖域表双退役——b30 NANITE_OVERRIDES回注链随之消亡，槽号留空不复用）
    for(uint32_t i = 0; i < FRAMES_IN_FLIGHT; i++)
    {
        EngineContext::RenderResource()->BindPrimitiveInstanceBuffer(i, primitiveInstanceBuffers[i].buffer);
        EngineContext::RenderResource()->BindPrimitiveBuffer(i, primitiveBuffers[i].buffer);   // ★拆分刀：A账本独立回注（b31）
    }
}

// ——A/B双层记账（12-09刀）：写当前帧页；分配器全局（账本帧无关，写广播靠组件每帧无条件重推——★12-14 updateTicks驻留门拆除，等统一判别条件）——
RenderMeshManager::PrimitiveAllocation RenderMeshManager::AllocatePrimitive(uint32_t numInstances)
{
    PrimitiveAllocation alloc;
    alloc.primitiveID = primitiveIdAllocator.Allocate();
    alloc.primitiveInstanceBase = primitiveInstanceIdAllocator.Allocate(numInstances).begin;
    if(verdictRecords.size() <= alloc.primitiveID) verdictRecords.resize(alloc.primitiveID + 1);
    verdictRecords[alloc.primitiveID] = {};     // 判决记录初值（SetVerdicts注册期重写）
    return alloc;
}

void RenderMeshManager::ReleasePrimitive(const PrimitiveAllocation& alloc, uint32_t numInstances)
{
    ReleaseVerdicts(alloc.primitiveID);  // 刀2：判决块桶号回收+cell清INVALID（公式寻址=无需模型）
    primitiveInstanceIdAllocator.Release(IndexRange{alloc.primitiveInstanceBase, numInstances});
    primitiveIdAllocator.Release(alloc.primitiveID);
}

// ===== 刀2：判决表/配方表 ================================================

// 循环1（v1=注册期事件；幂等）：评组件每段×每pass栏→RRM发桶→写判决cell
// 资格标准（刀4四列化=逐列镜像各pass处理器段级政策；列号语义=BinColOfMeshPass两本账）：
//   栏0=GBuffer(bOpaque&&!bSky) / 栏1=Depth(排Sky，Op||Ma) / 栏2=Forward(bTranslucent) / 栏3=Sky(bSky)
void RenderMeshManager::SetVerdicts(uint32_t primitiveID, Model* model, const std::vector<MaterialRef>* componentMaterials)
{
    // 组件壳：组装段材质解析终值数组（资产段材质⊕组件覆盖表）→Impl
    const uint32_t sectionCount = model ? model->GetSectionCount() : 0;
    std::vector<MaterialRef> materials(sectionCount, nullptr);
    for(uint32_t s = 0; s < sectionCount; s++)
    {
        MaterialRef material = model->GetSectionMaterial(s);
        if(componentMaterials && s < componentMaterials->size() && (*componentMaterials)[s])
            material = (*componentMaterials)[s];                // 组件按Section序覆盖
        materials[s] = material;
    }
    SetVerdicts(primitiveID, materials.data(), sectionCount);
}

// 模型级=块级事务壳（首判/全段重判入口）：整块回收+烙公式偏移+截断段数+循环段级（一套评段路径——评段
// 全权下放SetVerdict；本函数独占职责=缩段回收+record复位+截断告警=单段基座覆盖不了的块级事务）。
// ★12-14砍瘦刀重落：全块清FFFF删除——其真职责（表1出生态赎买）已上移RRM::Init一次性烙FFFF
// （ArrayBuffer出生=VMA垃圾+IndexAlloctor::Release零校验：不变量"record零⇒cells全FFFF"依赖此地基，
// 第一次落刀漏了初始条件只证了状态转移→变体B崩溃定罪，本版=正确形态）
void RenderMeshManager::SetVerdicts(uint32_t primitiveID, const MaterialRef* sectionMaterials, uint32_t sectionCount)
{
    ReleaseVerdicts(primitiveID);    // 幂等：块级全桶回收+record复位（缩段/空段退役唯一机制；重复注册/材质变更重评路径）

    PrimitiveVerdictRecord& rec = verdictRecords[primitiveID];
    rec.binTableOffset = primitiveID * DGC_BIN_PASS_COUNT * MAX_SECTION_COUNT_PER_COMPONENT;   // 公式恒定=空记录(0段)也自洽
    rec.sectionCount = sectionCount;
    if(rec.sectionCount > MAX_SECTION_COUNT_PER_COMPONENT)
    {
        rec.sectionCount = MAX_SECTION_COUNT_PER_COMPONENT;     // 超限截断+告警（定宽块边界）
        printf("[BinVerdict] WARN 组件%u段数%u超上限%u——尾部段不参与判决\n",
               primitiveID, sectionCount, MAX_SECTION_COUNT_PER_COMPONENT);
    }

    for(uint32_t s = 0; s < rec.sectionCount; s++)
        if(sectionMaterials[s]) SetVerdict(primitiveID, sectionMaterials[s], s);
}

// 段级=唯一评段核心（★12-13段级判决刀；变更驱动插槽：将来单段材质换只重评该段）：
// 该段4栏旧桶回收→重评发桶→rec修正（sectionCount max扩展+meshPassMask全块重算≤4×260 cell读=纳秒级）。
// binTableOffset公式无条件重设=未建块/真块状态区分消亡（primitiveID=0真块公式值恰=0，幂等无歧义）。
// 资格标准（刀4四列化=逐列镜像各pass处理器段级政策；列号语义=BinColOfMeshPass两本账）：
//   栏0=GBuffer(bOpaque&&!bSky) / 栏1=Depth(排Sky，Op||Ma) / 栏2=Forward(bTranslucent) / 栏3=Sky(bSky)
void RenderMeshManager::SetVerdict(uint32_t primitiveID, const MaterialRef& material, uint32_t section)
{
    if(verdictRecords.size() <= primitiveID) return;        // 合同=AllocatePrimitive已分配（防御返回）
    if(section >= MAX_SECTION_COUNT_PER_COMPONENT) return;  // 定宽块边界（截断段不评）

    auto& rrm = *EngineContext::RenderResource();
    PrimitiveVerdictRecord& rec = verdictRecords[primitiveID];
    rec.binTableOffset = primitiveID * DGC_BIN_PASS_COUNT * MAX_SECTION_COUNT_PER_COMPONENT;

    uint32_t* cells = (uint32_t*)rrm.GetVerdictTableBuffer()->Map();
    cells += rec.binTableOffset;
    for(uint32_t col = 0; col < DGC_BIN_PASS_COUNT; col++)
    {
        uint32_t& c = cells[col * MAX_SECTION_COUNT_PER_COMPONENT + section];
        if(c != 0xFFFF) { rrm.ReleaseBin(c); c = 0xFFFF; }   // 该段旧桶回收（幂等）
    }
    if(material)
    {
        const MaterialRelevance r = material->GetRelevance();
        if(r.bOpaque && !r.bSky)                    { cells[0 * MAX_SECTION_COUNT_PER_COMPONENT + section] = rrm.AllocateBin(); }
        if(!r.bSky && (r.bOpaque || r.bMasked))     { cells[1 * MAX_SECTION_COUNT_PER_COMPONENT + section] = rrm.AllocateBin(); }
        if(r.bTranslucent)                          { cells[2 * MAX_SECTION_COUNT_PER_COMPONENT + section] = rrm.AllocateBin(); }
        if(r.bSky)                                  { cells[3 * MAX_SECTION_COUNT_PER_COMPONENT + section] = rrm.AllocateBin(); }
    }
    if(section + 1 > rec.sectionCount) rec.sectionCount = section + 1;   // 段级扩展（bake迟到新段）

    // meshPassMask=组件级"有效栏位掩码"（任一段在该栏有桶→置位）——段级更新后全块重算
    rec.meshPassMask = 0;
    for(uint32_t col = 0; col < DGC_BIN_PASS_COUNT; col++)
        for(uint32_t s = 0; s < rec.sectionCount; s++)
            if(cells[col * MAX_SECTION_COUNT_PER_COMPONENT + s] != 0xFFFF) { rec.meshPassMask |= (1u << col); break; }
}

// 判决块回收：公式寻址（binTableOffset=f(primitiveID)）→逐cell释桶→清INVALID；记录清零
void RenderMeshManager::ReleaseVerdicts(uint32_t primitiveID)
{
    if(verdictRecords.size() <= primitiveID) return;
    const PrimitiveVerdictRecord& rec = verdictRecords[primitiveID];
    if(rec.sectionCount == 0 && rec.meshPassMask == 0) return;  // 未建哨兵（全零=无判决）
    auto& rrm = *EngineContext::RenderResource();
    uint32_t* cells = (uint32_t*)rrm.GetVerdictTableBuffer()->Map();
    cells += rec.binTableOffset;
    for(uint32_t i = 0; i < DGC_BIN_PASS_COUNT * MAX_SECTION_COUNT_PER_COMPONENT; i++)
    {
        if(cells[i] != 0xFFFF) { rrm.ReleaseBin(cells[i]); cells[i] = 0xFFFF; }
    }
    verdictRecords[primitiveID] = {};
}

void RenderMeshManager::SetPrimitiveRow(const PrimitiveRow& row, uint32_t primitiveID)
{
    primitiveBuffers[EngineContext::ThreadPool()->ThreadFrameIndex()].SetData(row, primitiveID);
}

void RenderMeshManager::SetPrimitiveInstanceRow(const PrimitiveInstanceRow& row, uint32_t primitiveInstanceID)
{
    primitiveInstanceBuffers[EngineContext::ThreadPool()->ThreadFrameIndex()].SetData(row, primitiveInstanceID);
}

void RenderMeshManager::SetPrimitiveInstanceRows(const PrimitiveInstanceRow* rows, uint32_t first, uint32_t count)
{
    PrimitiveInstanceRow* dst = (PrimitiveInstanceRow*)primitiveInstanceBuffers[EngineContext::ThreadPool()->ThreadFrameIndex()].buffer->Map();
    memcpy(&dst[first], rows, count * sizeof(PrimitiveInstanceRow));
}



void RenderMeshManager::Tick()
{
    PrepareMeshPass();

    std::shared_ptr<CameraComponent> camera = EngineContext::World()->GetActiveScene()->GetActiveCamera();    // TODO
    if(camera) camera->UpdateCameraInfo();  // 更新相机数据
}

void RenderMeshManager::PrepareMeshPass()
{
    ENGINE_TIME_SCOPE(RenderMeshManager::PrepareMeshPass);

    // 回读上一帧的统计数据
    std::shared_ptr<EmitDrawPass> cullingPass = std::dynamic_pointer_cast<EmitDrawPass>(EngineContext::Render()->GetPasses()[EMIT_DRAW_PASS]);
    if(cullingPass) cullingPass->CollectStatisticDatas();

    // 遍历场景，获取绘制信息+参测primitive自报
    // TODO 场景的CPU端剔除
    // ★12-14 C层直连刀：CollectDrawBatch与CollectPrimitiveCullEntry同遍历双产出——unordered_map批
    //   反推/A行Map/哈希序三冗余消灭；契约=已注册即参测（over-report方向安全，见Drawable虚函数注）
    std::vector<MeshBatch> batches;
    std::vector<PrimitiveCullEntry> cullList;
    uint32_t primitiveInstanceCount = 0;

    auto rendererComponents = EngineContext::World()->GetActiveScene()->GetComponents<MeshRendererComponent>();     // 场景物体
    for(auto component : rendererComponents)
    {
        component->CollectDrawBatch(batches);
        component->CollectPrimitiveCullEntry(cullList, primitiveInstanceCount);
    }

    auto instancedComponents = EngineContext::World()->GetActiveScene()->GetComponents<InstancedMeshComponent>();   // ISM等价物（12-09 A/B双层刀配套）
    for(auto component : instancedComponents)
    {
        component->CollectDrawBatch(batches);
        component->CollectPrimitiveCullEntry(cullList, primitiveInstanceCount);
    }

    auto skybox = EngineContext::World()->GetActiveScene()->GetSkyBox();    // 天空盒
    if(skybox)
    {
        skybox->CollectDrawBatch(batches);
        skybox->CollectPrimitiveCullEntry(cullList, primitiveInstanceCount);
    }

    // ===== 刀3：C层派发表落盘（参测列表+meta清零重播种；count=0合法=空场景零工作组）=====
    {
        auto primitiveCullPass = std::dynamic_pointer_cast<PrimitiveCullPass>(EngineContext::Render()->GetPasses()[PRIMITIVE_CULL_PASS]);
        if(primitiveCullPass)
        {
            primitiveCullPass->CollectStatisticDatas();
            primitiveCullPass->SetPrimitiveCullList(cullList.data(), (uint32_t)cullList.size(), primitiveInstanceCount);
        }
    }

    // ===== （★12-16票据化刀：UploadCutRegRanges调用退役——注册范围表亡，卡映射=A行rtCard直写）=====

    // 交给各个meshpass的processor处理（meshPasses实存4槽=depth/gbuffer/thin/forward，
    // shadow/transparent槽从未注册；槽位=MESH_PASS_TYPE枚举值非数组序）
    for(auto& pass : EngineContext::Render()->GetMeshPasses())
    {
        if(!pass) continue;
        pass->GetMeshPassProcessor()->Process(batches);
    }
}

// （★12-16票据化刀：RegisterNaniteCutCard/UploadCutRegRanges双函数退役——卡映射=A行rtCard
//   组件OnUpdate直写（MeshRendererComponent::UploadPrimitiveRows），每帧注册流/快照上传链双亡）