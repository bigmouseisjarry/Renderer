#pragma once

#include "Function/Global/Definations.h"
#include "Function/Render/RenderResource/Buffer.h"          
#include "Function/Render/RenderResource/RenderStructs.h"   
#include "Core/Util/IndexAlloctor.h"
#include <array>
#include <vector>

class Model;
class Material;
typedef std::shared_ptr<Material> MaterialRef;

// 光栅域manager：**实例层+A/B双层记账**（12-09对齐UE GPUScene两级行：A=FPrimitiveSceneData/B=FInstanceSceneData）
//   A=PrimitiveRow组件行（公摊数据+实例区间地址票）/ B=PrimitiveInstanceRow实例行（primitiveInstanceID所指，恒存在——单摆放组件=N=1退化形态）
//   双缓冲双账本（12-12拆分刀：B=primitiveInstanceBuffers→GLSL PRIMITIVE_INSTANCES.instances，A=primitiveBuffers→GLSL PRIMITIVES.primitives）
// + meshpass绘制批次的收集与分发（光追域已抽往RenderRayTraceManager，
//   RT帧层(RRTM)→实例层(本类)→资产层(RNM)依赖单向）。
//   判定法则：模型的→RNM资产层；光栅这一帧的→本类；RT这一帧的→RRTM；所有域共用的→RRM池层。
class RenderMeshManager
{
public:
    void Init();
    void Tick();

    // ——A/B双层摆放表（旧AllocateObjectID/SetObjectInfo的接替者；12-09刀）——
    // 分配=1组件行+N实例行（N=1即普通组件退化形态，UE统一性教训：无第二种记账形态）
    // primitiveInstanceID（B行号/实例号）=全shader域钥匙；primitiveID=A行号（释放时需回传）
    struct PrimitiveAllocation { uint32_t primitiveID = 0xFFFFFFFFu; uint32_t primitiveInstanceBase = 0xFFFFFFFFu; };
    PrimitiveAllocation AllocatePrimitive(uint32_t numInstances = 1);
    void ReleasePrimitive(const PrimitiveAllocation& alloc, uint32_t numInstances);
    void SetPrimitiveRow(const PrimitiveRow& row, uint32_t primitiveID);
    void SetPrimitiveInstanceRow(const PrimitiveInstanceRow& row, uint32_t primitiveInstanceID);
    void SetPrimitiveInstanceRows(const PrimitiveInstanceRow* rows, uint32_t first, uint32_t count);

    // ===== 帧首剔除链刀2：判决表/配方表（两循环骨架）=====
    // 判决块记录（组件CPU簿记——A行票三字段的源头；binTableOffset=primitiveID×PASS×SEC公式恒定）
    struct PrimitiveVerdictRecord { uint32_t binTableOffset = 0; uint32_t meshPassMask = 0; uint32_t sectionCount = 0; };
    // 循环1（v1=注册期事件）：评组件每段×每pass栏→RRM发桶→写判决cell+记录；重复调用=先回收旧桶再重评（幂等）
    void SetVerdicts(uint32_t primitiveID, Model* model, const std::vector<MaterialRef>* componentMaterials);
    // ★12-13段级判决刀：模型级=块级事务壳（整块回收+截断段数+循环SetVerdict，一套评段路径——
    //   缩段回收/record复位/截断告警=壳独占职责；★12-14砍瘦=全块清FFFF删除，出生态赎买上移RRM::Init）；
    // 段级=唯一评段核心（变更驱动插槽——将来单段材质换只重评该段）
    void SetVerdicts(uint32_t primitiveID, const MaterialRef* sectionMaterials, uint32_t sectionCount);
    void SetVerdict(uint32_t primitiveID, const MaterialRef& material, uint32_t section);
    void ReleaseVerdicts(uint32_t primitiveID);
    const PrimitiveVerdictRecord& GetVerdictRecord(uint32_t primitiveID) const { return verdictRecords[primitiveID]; }
    uint32_t GetVerdictRecordCount() const { return (uint32_t)verdictRecords.size(); }   // pass填表边界

    // ——nanite域（★刀5：瞬态名单/覆盖域双退役；★12-16票据化刀：RegisterNaniteCutCard/UploadCutRegRanges/
    //   cutRegRangeBuffers族全退役——卡映射收拢A行rtCard字段（组件OnUpdate直写），注册流/每帧快照双亡）——

private:
    void PrepareMeshPass();

    // ★A/B账本拆分刀（12-12）：单页ObjectStorePage→双缓冲——①A/B容量与生命周期解耦（A=枢纽持续长个，
    //   B=瘦身定型）②runtime扩容解锁（独立块才能各自runtime-sized数组，RT_RECORD先例）③写侧偏移算术消失。
    //   GLSL侧：拆分刀时B块保名OBJECTS/A块新名COMPONENTS（保名技巧压回归面）；12-12词表刀后双改=PRIMITIVE_INSTANCES/PRIMITIVES
    std::array<ArrayBuffer<PrimitiveInstanceRow, MAX_PER_FRAME_PRIMITIVE_INSTANCE_SIZE>, FRAMES_IN_FLIGHT> primitiveInstanceBuffers;    // B账本（set1 b1 PRIMITIVE_INSTANCES.instances）
    std::array<ArrayBuffer<PrimitiveRow, MAX_PRIMITIVE_SIZE>, FRAMES_IN_FLIGHT> primitiveBuffers;        // A账本（set1 b31 PRIMITIVES.primitives）
    IndexAlloctor primitiveIdAllocator{ MAX_PRIMITIVE_SIZE };            // A账本分配器（全局账本，帧无关）
    IndexAlloctor primitiveInstanceIdAllocator{ MAX_PER_FRAME_PRIMITIVE_INSTANCE_SIZE };      // B账本分配器（连续区间分配）

    // ===== 刀2：判决块记录表（verdictRecords[primitiveID]——A行票源头；循环2查表1的边界）=====
    std::vector<PrimitiveVerdictRecord> verdictRecords;     // AllocatePrimitive时resize/初始化

};
