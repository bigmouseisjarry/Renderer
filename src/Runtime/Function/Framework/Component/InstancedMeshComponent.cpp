#include "InstancedMeshComponent.h"
#include "Function/Framework/Component/TransformComponent.h"
#include "Function/Framework/Component/TryGetComponent.h"
#include "Function/Global/EngineContext.h"
#include <cstdint>
#include <memory>

// ISM等价物实现（v1范围见.h头注）：case A模型+逐实例MeshBatch+B区间懒分配/计数变化重分配

InstancedMeshComponent::~InstancedMeshComponent()
{
    if(!EngineContext::Destroyed() && allocated)
        EngineContext::Render()->GetMeshManager()->ReleasePrimitive(allocation, lastAllocatedCount);
}

void InstancedMeshComponent::SetModel(ModelRef m)
{
    model = m;
    InitResource();
}

void InstancedMeshComponent::InitResource()
{
    if(allocated)
    {
        EngineContext::Render()->GetMeshManager()->ReleasePrimitive(allocation, lastAllocatedCount);
        allocated = false;
        primitiveInstanceBase = 0xFFFFFFFFu;
    }
    if(model) materials.resize(model->GetSectionCount());   // Section键表（镜像MRC约定）
}

void InstancedMeshComponent::OnInit()
{
    Component::OnInit();
    InitResource();
}

void InstancedMeshComponent::OnUpdate(float deltaTime)
{
    InitComponentIfNeed();
    RebuildGPURows();   // B区间重推+A/B行上传+判决自查（12-13重排刀：世界域职责归位——
                        //   原挂在CollectDrawBatch收集路径；世界Tick先于渲染Tick=WaitIdle硬屏障）
}

void InstancedMeshComponent::SetMaterial(MaterialRef material, uint32_t index)
{
    if(materials.size() <= index) materials.resize(index + 1);
    materials[index] = material;
}

MaterialRef InstancedMeshComponent::GetMaterial(uint32_t index)
{
    if(materials.size() > index) return materials[index];
    return nullptr;
}

uint32_t InstancedMeshComponent::AddInstance(const Mat4& localTransform)
{
    localTransforms.push_back(localTransform);
    transformDirty = true;      // 计数变化→下帧B区间重分配（连续性约束）
    return (uint32_t)localTransforms.size() - 1;
}

void InstancedMeshComponent::RemoveInstance(uint32_t index)
{
    if(index < localTransforms.size())
    {
        localTransforms.erase(localTransforms.begin() + index);
        transformDirty = true;
    }
}

void InstancedMeshComponent::SetInstanceTransform(uint32_t index, const Mat4& localTransform)
{
    if(index < localTransforms.size()) localTransforms[index] = localTransform;
}

void InstancedMeshComponent::EnsureAllocated(uint32_t n)
{
    // B区间连续性约束：计数变化=旧区间作废重分配（行内容下帧全量重推，无迁移成本）
    if(allocated && n == lastAllocatedCount) return;
    if(allocated) EngineContext::Render()->GetMeshManager()->ReleasePrimitive(allocation, lastAllocatedCount);
    allocation = EngineContext::Render()->GetMeshManager()->AllocatePrimitive(n);
    primitiveInstanceBase = allocation.primitiveInstanceBase;
    lastAllocatedCount = n;
    allocated = true;
    transformDirty = true;
}

void InstancedMeshComponent::RebuildGPURows()
{
    const uint32_t n = (uint32_t)localTransforms.size();
    if(n == 0 || !model) return;
    EnsureAllocated(n);

    // 判决自查（12-13重排刀：原首判空依赖RMM批对账重判——对账随重排退役，自查补位；
    // bake迟到段数变化→组件壳全段重判。ISM无nanite路径=首判后段数恒定，本自查恒过=零成本）
    auto meshManager = EngineContext::Render()->GetMeshManager();
    if(meshManager->GetVerdictRecord(allocation.primitiveID).sectionCount != model->GetSectionCount())
        meshManager->SetVerdicts(allocation.primitiveID, model.get(), &materials);

    // 组件基准变换（UE: GetComponentTransform()同位；无TransformComponent=Identity=实例即世界）
    Mat4 base = Mat4::Identity();
    if(auto transformComponent = TryGetComponent<TransformComponent>())
        base = transformComponent->GetModelMat();

    // A行：公摊+地址票（overrideBase=0——case A材质走命令firstInstance/记录行，不经覆盖域平铺表）
    // 刀1：+prevBaseTransform（速度=此×local，静态局部下正确）/钥匙1占位/表1票
    const auto& binRec = meshManager->GetVerdictRecord(allocation.primitiveID);
    PrimitiveRow arow = {};
    arow.baseTransform = base;
    arow.prevBaseTransform = prevBase;
    arow.binTableOffset = binRec.binTableOffset;
    arow.meshPassMask   = binRec.meshPassMask;
    arow.sectionCount   = binRec.sectionCount;
    arow.instanceOffset = primitiveInstanceBase;
    arow.numInstances = n;
    arow.naniteResourceEntry = 0xFFFFFFFFu;
    arow.sphere = model->FlattenedMesh().sphere;    // 资产局部球（C逐实例推导=此×world；v1=模型本地盒副本）
    arow.box = model->FlattenedMesh().box;
    EngineContext::Render()->GetMeshManager()->SetPrimitiveRow(arow, allocation.primitiveID);

    // B行批量（world=base×local 列主序合成；UE行主序 local*component 同构翻转）
    // 刀1瘦身：行=model+componentIndex（prevModel死=速度走A行prevBase）
    currentWorlds.resize(n);
    std::vector<PrimitiveInstanceRow> rows(n);
    for(uint32_t i = 0; i < n; i++)
    {
        currentWorlds[i] = base * localTransforms[i];
        rows[i].model = currentWorlds[i];
        rows[i].primitiveIndex = allocation.primitiveID;
    }
    EngineContext::Render()->GetMeshManager()->SetPrimitiveInstanceRows(rows.data(), primitiveInstanceBase, n);
    prevBase = base;                // 速度源滚动（v1每帧全量重推=prev恒上帧）
    transformDirty = false;
}

void InstancedMeshComponent::CollectPrimitiveCullEntry(std::vector<PrimitiveCullEntry>& cullList, uint32_t& primitiveInstanceCount)
{
    if(!model || localTransforms.empty()) return;   // CollectDrawBatch同款活判据（未装载=无A行语义）
    uint32_t flags = 0;
    const uint32_t sectionCount = model->GetSectionCount();
    for(uint32_t s = 0; s < sectionCount; s++)      // sky域探查=段材质解析（CollectDrawBatch同款：组件覆盖⊕资产）
    {
        MaterialRef material = model->GetSectionMaterial(s);
        if(materials.size() > s && materials[s]) material = materials[s];
        if(material && material->GetRelevance().bSky) { flags = 0x1u; break; }   // bit0=forceVisible
    }
    cullList.push_back({allocation.primitiveID, flags});    // A行号=分配票（EnsureAllocated已在上游OnUpdate跑过）
    primitiveInstanceCount += (uint32_t)localTransforms.size();     // 与A行numInstances同源（RebuildGPURows）
}

void InstancedMeshComponent::CollectDrawBatch(std::vector<MeshBatch>& batches)
{
    if(!model || localTransforms.empty()) return;

    // 纯产批（12-13重排刀：RebuildGPURows归位OnUpdate——收集只读组件状态；
    //   allocation/primitiveInstanceBase世界域已就绪）逐实例×逐段产批（12-13段级收集刀：批=A行×材质段；实例=B行号钥匙，UE同位的instanceCount
    // 折叠=cmd管线差异，我们行粒度自持；材质覆盖解析收集期到终值）
    const uint32_t n = (uint32_t)localTransforms.size();
    const uint32_t sectionCount = model->GetSectionCount();
    for(uint32_t i = 0; i < n; i++)
    {
        for(uint32_t s = 0; s < sectionCount; s++)
        {
            MaterialRef material = model->GetSectionMaterial(s);
            if(materials.size() > s && materials[s]) material = materials[s];
            if(!material) continue;
            const MaterialRelevance relevance = material->GetRelevance();
            if(!relevance.raw) continue;

            MeshBatch batch = {};
            batch.primitiveInstanceID = primitiveInstanceBase + i;
            batch.primitiveID = allocation.primitiveID;    // 刀2：循环2查判决块钥匙
            batch.sectionIndex = s;
            batch.material = material;
            batch.relevance = relevance;
            batch.flattenModel = model;
            batches.push_back(batch);
        }
    }
}

void InstancedMeshComponent::CollectAccelerationStructureInstance(std::vector<RHIAccelerationStructureInstanceInfo>& instances, std::vector<RTRecordRow>& recordRows, std::vector<uint32_t>& instanceModelRows)
{
    // v1=经典路径逐实例展开（镜像MRC case A分支；nanite+ISM挂账）
    if(!model || model->IsNanite() || model->GetSectionCount() == 0 || currentWorlds.size() != localTransforms.size())
        return;

    const uint32_t n = (uint32_t)localTransforms.size();
    for(uint32_t i = 0; i < n; i++)
    {
        MaterialRef material = materials.empty() ? nullptr : materials[0];
        if(!material) continue;

        // 记录行段（每Section一行；镜像MRC收集期解析）
        const uint32_t recordBase = (uint32_t)recordRows.size();
        for(uint32_t s = 0; s < model->GetSectionCount(); s++)
        {
            MaterialRef sectionMaterial = model->GetSectionMaterial(s);
            if(s < materials.size() && materials[s]) sectionMaterial = materials[s];
            recordRows.push_back({
                model->GetVertexBuffer()->vertexID,
                model->GetIndexBuffer()->indexID,
                model->Section(s).firstIndex,
                sectionMaterial ? sectionMaterial->GetMaterialID() : 0});
        }

        RHIAccelerationStructureInstanceInfo info = {};
        info.instanceIndex = primitiveInstanceBase + i;      // B行号=实例钥匙（RT命中链回查同一张表）
        info.mask = RHI_INSTANCE_MASK_SCENE | (material->CastShadow() ? RHI_INSTANCE_MASK_SHADOW_CASTER : 0);
        info.shaderBindingTableOffset = recordBase;
        info.blas = model->GetBLAS();               // 同资产共享BLAS（摆放只带变换——UE GRayTracingGeometryManager同思想）
        Math::Mat3x4(currentWorlds[i], &info.transform[0][0]);

        instanceModelRows.push_back(0xFFFFFFFFu);   // 经典BLAS实例：GPU patch跳过
        instances.push_back(info);
    }
}
