#include "MeshRendererComponent.h"
#include "Core/Event/Event.h"
#include "Core/Math/BoundingBox.h"
#include "Core/Math/Math.h"
#include "Function/Framework/Component/TransformComponent.h"
#include "Function/Framework/Component/TryGetComponent.h"
#include "Function/Global/Definations.h"
#include "Function/Global/EngineContext.h"
#include <cstdint>
#include <memory>

MeshRendererComponent::~MeshRendererComponent()
{
    if(!EngineContext::Destroyed())
    {
        if(primitiveInstanceID != 0xFFFFFFFFu)
            EngineContext::Render()->GetMeshManager()->ReleasePrimitive({primitiveID, primitiveInstanceID}, 1);
    }
}

void MeshRendererComponent::InitResource()
{
    if(primitiveInstanceID != 0xFFFFFFFFu)
        EngineContext::Render()->GetMeshManager()->ReleasePrimitive({primitiveID, primitiveInstanceID}, 1);
    if(model)
    {
        // 单摆放=A/B各一行（N=1退化形态；12-09 A/B双层刀）。
        //   materials.resize两路径无条件（用户定形）：Section键表结构不变量——长度恒=Section数，
        //   null槽=无覆盖（材质0），保无守卫消费者（ComponentWidget按SectionCount直索引）不OOB
        const uint32_t sectionCount = model->GetSectionCount();
        const auto allocation = EngineContext::Render()->GetMeshManager()->AllocatePrimitive(1);
        primitiveID = allocation.primitiveID;
        primitiveInstanceID = allocation.primitiveInstanceBase;     // primitiveInstanceID=B行号（实例号）——全shader域钥匙语义不变
        materials.resize(sectionCount);

        // A行：公摊+地址票（instanceOffset=objectID因N=1；overrideBase由nanite注册期每帧回写）
        // 刀1：+prevBaseTransform（速度推导）/钥匙1/表1票；sphere/box语义=资产局部球盒
        componentRow = {};
        componentRow.instanceOffset = primitiveInstanceID;
        componentRow.numInstances = 1;
        componentRow.prevBaseTransform = Mat4::Identity();  // 初值Identity；OnUpdate每帧以prevModel覆盖
        componentRow.naniteResourceEntry = model->IsNanite()
            ? EngineContext::Render()->GetNaniteManager()->GetNaniteAssetRow(model.get())   //真资源入口=RNM资产表行号（异步bake未定=INVALID→合成/traversal跳过，下帧自愈）
            : 0xFFFFFFFFu;  // 0xFFFFFFFF=传统组件=路由位（合成钥匙1分流/traversal钥匙1分流共用）
        componentRow.sphere = model->FlattenedMesh().sphere;    // 资产局部球（C逐实例推导=此×world；纯几何事实无条件抄——
        componentRow.box = model->FlattenedMesh().box;          //   bake前段0的球无读者（段0产不出批=不进派发表），抄默认值无害；
                                                                //   bake迟到真值由OnUpdate每帧补抄自动落地）
        // 刀2循环1（注册期）：判决表构建+票抄进A行（binTableOffset=f(primitiveID)公式，终身不变）
        EngineContext::Render()->GetMeshManager()->SetVerdicts(primitiveID, model.get(), &materials);
        const auto& binRec = EngineContext::Render()->GetMeshManager()->GetVerdictRecord(primitiveID);
        componentRow.binTableOffset = binRec.binTableOffset;
        componentRow.meshPassMask   = binRec.meshPassMask;
        componentRow.sectionCount   = binRec.sectionCount;
        // B行：刀1瘦身=model+componentIndex（prevModel/球/scale/box/debugData死亡——见RenderStructs.h刀1注）
        instanceRow = {};
        instanceRow.primitiveIndex = primitiveID;
    }
}

void MeshRendererComponent::OnInit()
{
    Component::OnInit();
    InitResource();
}

void MeshRendererComponent::OnUpdate(float deltaTime)
{
    InitComponentIfNeed();
    UploadPrimitiveRows();
}

void MeshRendererComponent::SetModel(ModelRef model) 					
{ 
    this->model = model; 
    InitResource();
}

void MeshRendererComponent::SetMaterial(MaterialRef material, uint32_t index)
{
    if(materials.size() <= index) 
    {
        this->materials.resize(index + 1);
    }
    materials[index] = material;
}

void MeshRendererComponent::SetMaterials(std::vector<MaterialRef> materials, uint32_t firstIndex)
{
    if(this->materials.size() <= firstIndex + materials.size()) 
    {
        this->materials.resize(firstIndex + materials.size() + 1);
    }
    for(uint32_t i = 0; i < materials.size(); i++)
    {
        uint32_t index = i + firstIndex;
        this->materials[index] = materials[i];
    }
}

MaterialRef MeshRendererComponent::GetMaterial(uint32_t index)
{
    if(materials.size() > index) return materials[index];
    return nullptr;
}

void MeshRendererComponent::UploadPrimitiveRows()
{
    if(model->IsNanite())
    {
        // ★RT票据化刀：卡映射收拢A行rtCard（原RegisterNaniteCutCard每帧注册流/cutRegRanges表退役——
        //   映射=一次性事实非每帧流；INVALID=RT注册未定→C层bit1过滤跳过，下帧自愈）
        componentRow.rtCard = model->GetClusterWritebackRow();
        // 真资源入口id回写（资产表行号，INVALID=未注册自愈跳过）
        componentRow.naniteResourceEntry = EngineContext::Render()->GetNaniteManager()->GetNaniteAssetRow(model.get());
    }

    // 判决自查+票同步（12-13重排刀：判决=组件状态对表1的投影，投影时机=组件变动/资产就绪=OnUpdate，
    // 非收集时刻——RMM批对账随重排退役，本自查=唯一stale哨兵：bake迟到段数变化→组件壳全段重判；
    // 重判后重取fresh票直接落地。binTableOffset公式恒定免刷）
    {
        auto meshManager = EngineContext::Render()->GetMeshManager();
        if(meshManager->GetVerdictRecord(primitiveID).sectionCount != model->GetSectionCount())
            meshManager->SetVerdicts(primitiveID, model.get(), &materials);
        const auto& binRec = meshManager->GetVerdictRecord(primitiveID);
        componentRow.meshPassMask = binRec.meshPassMask;
        componentRow.sectionCount = binRec.sectionCount;
    }

    // 此处涉及提交物体数据，需要等待帧栅栏////////////////////////////////////////////
    // TODO 换个位置写
    std::shared_ptr<TransformComponent> transformComponent = TryGetComponent<TransformComponent>();
    if(!transformComponent) return;

    Mat4 transform = transformComponent->GetModelMat();

    // sphere/box每帧无条件补抄（幂等：资产事实恒定；bake迟到时InitResource抄的是默认值，
    //   bake完成后FlattenedMesh真值经nanite每帧无条件双写自动落地）
    componentRow.sphere = model->FlattenedMesh().sphere;
    componentRow.box = model->FlattenedMesh().box;

    // A/B双层行回写（12-09刀）：A行=基准变换+overrideBase（nanite每帧无条件——平铺表随重建移位）；B行=实例变换
    // 刀1：B行只剩model；速度=A行.prevBaseTransform×model（prevBase=上帧transform，函数尾滚动）
    // ★12-14：updateTicks驻留门拆除（挂账设计暂删——"统一判别条件"定案后再回来做）：每帧无条件上传，
    //   FIF双页轮转各写各帧=恒新鲜（正确性=驻留窗；代价=每帧A/B行各一次写，可忽略；
    //   顺带消灭nanite驻留窗内A/B行双写）；RT实例transform源currentModel随之每帧跟进
    componentRow.prevBaseTransform = prevModel;
    currentModel = transform;
    componentRow.baseTransform = transform;         // N=1：组件基准=世界变换
    instanceRow.model = currentModel;
    EngineContext::Render()->GetMeshManager()->SetPrimitiveRow(componentRow, primitiveID);
    EngineContext::Render()->GetMeshManager()->SetPrimitiveInstanceRow(instanceRow, primitiveInstanceID);

    prevModel = transform;
}

void MeshRendererComponent::CollectDrawBatch(std::vector<MeshBatch>& batches)
{
    // 纯产批（12-13重排刀：nanite注册/判决维护/A-B行上传全部归位OnUpdate（UploadPrimitiveRows），
    //   世界域先行（EngineContext::MainLoopInternal的WaitIdle屏障）——收集只读组件状态）
    // case A/nanite批次内容同构，唯一定制点=clusterID路由哨兵。
    // 逐段产批（12-13段级收集刀：批=A行×材质段=收集原子；材质覆盖解析收集期到终值——
    // 资产段材质⊕组件覆盖表=循环2旧解析逻辑前移；段级relevance=pass拒绝唯一依据，并集概念退役）
    const uint32_t sectionCount = model->GetSectionCount();
    for(uint32_t s = 0; s < sectionCount; s++)
    {
        MaterialRef material = model->GetSectionMaterial(s);
        if(materials.size() > s && materials[s]) material = materials[s];
        if(!material) continue;
        const MaterialRelevance relevance = material->GetRelevance();
        if(!relevance.raw) continue;

        MeshBatch batch = {};
        batch.primitiveInstanceID = primitiveInstanceID;
        batch.primitiveID = primitiveID;    // 刀2：循环2查判决块钥匙
        batch.sectionIndex = s;
        batch.material = material;
        batch.relevance = relevance;
        batch.flattenModel = model;
        batches.push_back(batch);
    }
}

void MeshRendererComponent::CollectPrimitiveCullEntry(std::vector<PrimitiveCullEntry>& cullList, uint32_t& primitiveInstanceCount)
{
    if(primitiveID == 0xFFFFFFFFu) return;          // 未注册=不参测
    uint32_t flags = 0;
    const uint32_t sectionCount = model->GetSectionCount();
    for(uint32_t s = 0; s < sectionCount; s++)      // sky域探查=段材质解析（CollectDrawBatch同款：组件覆盖⊕资产）
    {
        MaterialRef material = model->GetSectionMaterial(s);
        if(materials.size() > s && materials[s]) material = materials[s];
        if(material && material->GetRelevance().bSky) { flags = 0x1u; break; }   // bit0=forceVisible
    }
    cullList.push_back({primitiveID, flags});
    primitiveInstanceCount += 1;                    // N=1（A行numInstances同源）
}

void MeshRendererComponent::CollectAccelerationStructureInstance(std::vector<RHIAccelerationStructureInstanceInfo>& instances, std::vector<RTRecordRow>& recordRows, std::vector<uint32_t>& instanceModelRows)
{
    std::shared_ptr<TransformComponent> transformComponent = TryGetComponent<TransformComponent>();
    if(!transformComponent) return;

    // v2每模型一实例（per-Model BLAS，每Section一geometry；实例数从sum(submesh)降到sum(model)）
    // v2Nanite模型走cluster分支（per-section BLAS+哨兵行，legacy契约）
    if(model->GetSectionCount() > 0 && !model->IsNanite())
    {
        MaterialRef material = model->GetSectionMaterial(0);           // 模型首段材质（默认）
        if(materials.size() > 0 && materials[0]) material = materials[0];   // 组件按Section序覆盖
        if(material)
        {
            // v2记录行收集——先取基行（=append前的行数，行0哨兵恒驻故从1起），
            // 再append本模型行段（每Section一行：模型级钥匙+IB窗口起点+段材质）。
            // 材质按组件材质解析（镜像MeshPass光栅路径的Section覆盖），RT/光栅材质口径一致
            const uint32_t recordBase = (uint32_t)recordRows.size();
            for(uint32_t i = 0; i < model->GetSectionCount(); i++)
            {
                MaterialRef sectionMaterial = model->GetSectionMaterial(i);
                if(i < materials.size() && materials[i]) sectionMaterial = materials[i];   // 组件按Section序覆盖
                recordRows.push_back({
                    model->GetVertexBuffer()->vertexID,
                    model->GetIndexBuffer()->indexID,
                    model->Section(i).firstIndex,
                    sectionMaterial ? sectionMaterial->GetMaterialID() : 0});
            }

            RHIAccelerationStructureInstanceInfo info = {};
            info.instanceIndex = primitiveInstanceID;
            info.mask = RHI_INSTANCE_MASK_SCENE | (material->CastShadow() ? RHI_INSTANCE_MASK_SHADOW_CASTER : 0);
            info.shaderBindingTableOffset = recordBase;     // v2模型记录表基行（SBT索引=基行+geometryIndex，两侧算术同构）
            info.blas = model->GetBLAS();
            Math::Mat3x4(currentModel, &info.transform[0][0]);

            instanceModelRows.push_back(0xFFFFFFFFu);   // 经典BLAS实例：非薄顶盖，GPU patch跳过
            instances.push_back(info);
        }
        return;
    }

    // Nanite模型级单实例——blas=当帧槽薄顶盖（traversal切割簇的CLAS薄组装，RT/光栅同切割）。
    // 刀C起引用=cblas资源官方注册地址（占位，真址IMPLICIT回写GPU patch覆写）；未注册（目的地盒空，
    // 加载竞态窗口）则本帧不提交=RT零贡献，下帧自然补上
    if(model->IsNanite())
    {
        MaterialRef material = materials.empty() ? nullptr : materials[0];
        if(material)
        {
            RHIAccelerationStructureInstanceInfo info = {};
            info.instanceIndex = primitiveInstanceID;
            info.mask = RHI_INSTANCE_MASK_SCENE | (material->CastShadow() ? RHI_INSTANCE_MASK_SHADOW_CASTER : 0);
            info.shaderBindingTableOffset = 0;   // nanite命中=clusterID分支先于记录行读取，此偏移对nanite不可达
            // bisect legacy逃生分支随过渡BLAS退役删除（薄顶盖IMPLICIT转正后
            //   无回退形态；thin cap实例无条件提交
            // cblas资源引用+旁表行都从Model目的地盒取（manager注册期写入；收集零manager调用——与case A分支同构）
            const RHIClusterBottomLevelStructureRef cbls = model->GetClusterBottomLevel(
                EngineContext::ThreadPool()->ThreadFrameIndex());
            if(!cbls || model->GetClusterWritebackRow() == 0xFFFFFFFFu) return;    // 未注册（加载竞态窗）=本帧不提交，下帧自然补上
            info.cblas = cbls;    // 占位官方地址（真址IMPLICIT回写GPU patch覆写）
            Math::Mat3x4(currentModel, &info.transform[0][0]);

            // 旁表行=薄顶盖回写表行（池下标）——GPU patch CS据此把引用字段
            //   覆写为本帧build回写地址（占位在TLAS build前必被覆写）
            instanceModelRows.push_back(model->GetClusterWritebackRow());
            instances.push_back(info);
        }
        return;
    }

    // legacy submesh三循环退役——双死实证：①不可达（摊平=万能前端恒跑，
    //   非nanite模型必有Section>0=被上方经典路径捕获；本循环只在Section==0时触达=零几何无实例可提交）
    //   ②submesh.blas恒null——哨兵sbtOffset赋值随之消灭
}

// CollectSurfaceCacheTask已随SC退役
