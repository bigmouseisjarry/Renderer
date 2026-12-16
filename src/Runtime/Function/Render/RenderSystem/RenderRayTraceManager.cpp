#include "RenderRayTraceManager.h"
#include "Function/Render/RenderResource/RenderNaniteManager.h"
#include "Function/Framework/Component/MeshRendererComponent.h"
#include "Function/Global/EngineContext.h"
#include "Function/Render/RenderResource/Model.h"
#include "Function/Render/RHI/RHIStructs.h"
#include <cstdlib>
#include <cstring>

void RenderRayTraceManager::Init()
{
    // 每帧槽一份TLAS（构造含空BUILD占位；槽i恒BUILD到本槽storage，在飞隔离由双槽+帧槽fence承担）。
    // （乒乓peer互指/mode推导/srcStorage对端读边/SetTLAS池绑已全部随恒BUILD+set2迁移退役——
    //  TLASUpdatePass只剩Write(storage)+Execute，AS描述符随set2边逐pass写）
    for(uint32_t i = 0; i < FRAMES_IN_FLIGHT; i++)
        tlas[i] = EngineContext::RHI()->CreateTopLevelAccelerationStructure({
            .maxInstance = MAX_PER_FRAME_PRIMITIVE_INSTANCE_SIZE});

    // v2RT记录表GPU buffer（query形态读源，与SBT payload同源同内容）。
    // 帧初CPU写=序无关纯集成员（B账本同模式）；buffer归RT域，经回注接口补set1 b29描述符
    // （RenderResourceManager先于本类Init，其池集已按布局分配，此处只写描述符）
    recordRowBuffer = EngineContext::RHI()->CreateBuffer({
        .size = rtRecordCapacity * sizeof(RTRecordRow),
        .memoryUsage = MEMORY_USAGE_CPU_TO_GPU,
        .type = RESOURCE_TYPE_RW_BUFFER,
        .creationFlag = BUFFER_CREATION_PERSISTENT_MAP});
    memset(recordRowBuffer->Map(), 0xFF, rtRecordCapacity * sizeof(RTRecordRow));   // 全0xFF起步=哨兵语义
    EngineContext::RenderResource()->SetRTRecordBuffer(recordRowBuffer);

    // 薄顶盖喂数+CLAS表九件stub起步（4096B=原GrowThinCapBuffer翻倍机器从零的首档；元素数=字节/步长）。
    // buffer为NULL则边跳过=哨兵描述符进池化set缓存，模型加载后换不回来）。加载期grow换血：contract每帧
    // 重读getter→descriptors逐帧重写=换血自愈（一次性锁存的只有b29/b30回注族，b29容量恒定无重建）。
    // 类型=构造期常量：refs/infos=build input要BUILD_INPUT_READ_ONLY、dst要AS_STORAGE
    //（VUID-12305/12307步0教训）；scratch=FORCE_ALIGNMENT（VUID对齐要求）
    for(uint32_t s = 0; s < FRAMES_IN_FLIGHT; s++)
    {
        thinCapRefBuffer[s].Init(RESOURCE_TYPE_RW_BUFFER | RESOURCE_TYPE_RAY_TRACING, 4096);
        thinCapRefBuffer[s].SetDebugName("ThinCapRef_s" + std::to_string(s));
        thinCapInfoBuffer[s].Init(RESOURCE_TYPE_RW_BUFFER | RESOURCE_TYPE_RAY_TRACING, 4096);
        thinCapInfoBuffer[s].SetDebugName("ThinCapInfo_s" + std::to_string(s));
        thinCapDstBuffer[s].Init(RESOURCE_TYPE_RW_BUFFER | RESOURCE_TYPE_RAY_TRACING, 512);
        thinCapDstBuffer[s].SetDebugName("ThinCapDst_s" + std::to_string(s));
        thinCapSizeBuffer[s].Init(RESOURCE_TYPE_RW_BUFFER | RESOURCE_TYPE_RAY_TRACING, 1024);
        thinCapSizeBuffer[s].SetDebugName("ThinCapSize_s" + std::to_string(s));
        thinCapScratch[s].Init(RESOURCE_TYPE_RW_BUFFER, 4096, BUFFER_CREATION_PERSISTENT_MAP | BUFFER_CREATION_FORCE_ALIGNMENT);
        thinCapScratch[s].SetDebugName("ThinCapScratch_s" + std::to_string(s));
        thinCapModelRowBuffer[s].Init(RESOURCE_TYPE_RW_BUFFER | RESOURCE_TYPE_RAY_TRACING, 1024);
        thinCapModelRowBuffer[s].SetDebugName("ThinCapModelRow_s" + std::to_string(s));
    }
    clasAddressTable.Init(RESOURCE_TYPE_RW_BUFFER, 512);    // 地址表纯shader storage读，RW即够
                                                            //（旧stub RW|RT为惯性超配，grown路径从来只建RW）
    clasAddressTable.SetDebugName("CLASAddrTable");
    clasPageClusterBases.Init(RESOURCE_TYPE_RW_BUFFER | RESOURCE_TYPE_RAY_TRACING, 1024);
    clasPageClusterBases.SetDebugName("CLASPageClusterBases");
    thinCapRegionBases.Init(RESOURCE_TYPE_RW_BUFFER | RESOURCE_TYPE_RAY_TRACING, 1024);
    thinCapRegionBases.SetDebugName("ThinCapRegionBases");
    for(uint32_t s = 0; s < FRAMES_IN_FLIGHT; s++)
    {
        cutErrorBuffer[s].Init(RESOURCE_TYPE_RW_BUFFER, 4096);
        cutErrorBuffer[s].SetDebugName("RTCutErrors_s" + std::to_string(s));
    }

    // 薄顶盖合并池起步即建满容量
    // 与九件stub同哲学；AS内存不可拷贝搬迁=不可grow，容量固定一次性分配不变）。原首模型惰性创建退役。
    // 显存驻留
    thinCapPoolBuffer = EngineContext::RHI()->CreateBuffer({
        .size = NANITE_THIN_CAP_SLOT_BYTES * FRAMES_IN_FLIGHT,
        .memoryUsage = MEMORY_USAGE_GPU_ONLY,
        .type = RESOURCE_TYPE_RAY_TRACING,
        .creationFlag = BUFFER_CREATION_FORCE_ALIGNMENT});
    thinCapPoolBuffer->SetDebugName("ThinCapMergedPool_2x32MB");   // 刀E命名后置API
    clasTotalBytes += NANITE_THIN_CAP_SLOT_BYTES * FRAMES_IN_FLIGHT;
}

void RenderRayTraceManager::Tick()
{
#if ENABLE_RAY_TRACING
    PrepareRayTracePass();
#endif
}

// 注册=纯帧域（全局表段/thin-cap carve/户口/喂数扩容）——clasp自建已在Model侧完成
// （Model::BuildClusterAccelerationStructurePool：装配+NV批量build一体构造，资产域归位消掉
// "manager隔访问器掏私有嵌套"错位）。逐簇地址进全局u64表（模型clusterBase+模型内簇号寻址；
// 步2 traversal查表组装薄顶盖引用）。clusterID={page:16,clusterInPage:16}全局打包——命中侧解页的唯一钥匙。
// 幂等：重入模型跳过（镜像UploadNanitePages）；显存账随[CLAS]日志
void RenderRayTraceManager::RegisterNaniteRTAsset(Model* model)
{
    std::lock_guard<std::mutex> lock(clasMutex);    // RT域全局表互斥（账本已迁RNM——卡操作经其API自带账本锁）
    auto naniteManager = EngineContext::Render()->GetNaniteManager();
    if(naniteManager->IsRTCardRegistered(model)) return;    // 幂等：重入跳过（卡API内部亦查=双保险）

    RHIClusterAccelerationStructurePoolRef clasp = model->GetClasp();
    if(!clasp) { ENGINE_LOG_WARN("[CLAS] model has no clasp (assembly skipped), skip registration"); return; }

    const uint32_t pageBase = naniteManager->GetModelPageBase(model);
    if(pageBase == 0xFFFFFFFFu)
    {
        ENGINE_LOG_WARN("[CLAS] model not registered in nanite manager, skip");
        return;
    }
    const uint32_t clusterCount = clasp->GetClusterCount();

    // ---- 步2：薄顶盖基建（per-model AS槽两帧槽半区——加载期一次分配永不搬迁，AS内存不可拷贝搬迁） ----
    auto backend = EngineContext::RHI();
    const uint64_t thinCapSizeRaw = backend->QueryClusterBottomLevelBuildSizeNV(clusterCount, clusterCount);
    constexpr uint32_t THIN_CAP_ALIGN = 256;    // bottomLevelByteAlignment（步0实测；保守常量，properties实测值同）
    const uint64_t halfBytes = (thinCapSizeRaw + THIN_CAP_ALIGN - 1) / THIN_CAP_ALIGN * THIN_CAP_ALIGN;

    const uint64_t poolBytes = clasp->GetPoolBuffer() ? clasp->GetPoolBuffer()->GetInfo().size : 0;   // 显存账口径（宿主在clasp资源内保活）
    clasTotalBytes += poolBytes;

    // （合并池已Init起步即建满——
    if(thinCapPoolCursor + halfBytes > NANITE_THIN_CAP_SLOT_BYTES)
        LOG_FATAL("[CLAS] thin cap merged pool exhausted: %u MB used + %u MB needed > %u MB slot capacity — raise NANITE_THIN_CAP_SLOT_BYTES",
            (uint32_t)(thinCapPoolCursor / (1024 * 1024)), (uint32_t)(halfBytes / (1024 * 1024)),
            (uint32_t)(NANITE_THIN_CAP_SLOT_BYTES / (1024 * 1024)));

    // cblas代理创建——每槽一carve+户口，
    // 逐槽存入Model目的地盒（薄顶盖carve尺寸查询对账=halfBytes，尺寸随资源GetSize可查）。
    // 户口使TLAS instance引用合规——对象生存期随cblas资源（arenaBuffer引用保活）
    for(uint32_t s = 0; s < FRAMES_IN_FLIGHT; s++)
    {
        // offset必须=全地址偏移（含槽基s*32MB）——首版误传槽内cursor=slot1对象错建在slot0偏移上
        // （驱动按范围去重→official回slot0地址→slot1引用仍未注册，VUID12281残留546的根因）。
        // 地址一致性由cblas构造内的official(AS官方查询)==raw(arena基址+offset)FATAL门权威保障
        RHIClusterBottomLevelStructureInfo cblsInfo = {};
        cblsInfo.arenaBuffer = thinCapPoolBuffer;
        cblsInfo.offset = (uint64_t)s * NANITE_THIN_CAP_SLOT_BYTES + thinCapPoolCursor;
        cblsInfo.size = halfBytes;
        RHIClusterBottomLevelStructureRef cbls = backend->CreateClusterBottomLevelStructure(cblsInfo);
        model->DepositClusterBottomLevel(s, cbls);
    }
    thinCapPoolCursor += halfBytes;
    const uint32_t refRegionBase = thinCapRegionCursor; // 引用区域前缀和（uvec2条目单位）
    thinCapRegionCursor += clusterCount;
    // 卡注册（12-05账本统一：唯一住址=RNM卡）——簇基址分配+writebackRow=卡下标（显式字段化）
    uint32_t writebackRow = 0xFFFFFFFFu, clusterBase = 0;
    if(!naniteManager->RegisterRTCard(model, clusterCount, poolBytes, refRegionBase, writebackRow, clusterBase))
    {
        ENGINE_LOG_WARN("[CLAS] RT card registration failed (no asset card), skip");
        return;
    }
    model->DepositClusterWritebackRow(writebackRow);                 // 目的地盒最后写（收集线程要么全见要么见空）

    // （★12-16票据化刀：RT切割静态装配料append退役——cutDescriptor/cutRootBuffer双亡，
    //   走树根自NANITE_ASSET_TABLE资产行；A行rtCard由组件OnUpdate写=GetClusterWritebackRow））

    // 误差行出生即写全槽virgin态（NaN全1=比较恒false=最粗）——杜绝扩容区域的undefined
    // 窗口；walk原子交换=认领+自净=N+2槽复用链条闭合，零reset pass
    for(uint32_t s = 0; s < FRAMES_IN_FLIGHT; s++)
    {
        cutErrorBuffer[s].Reserve(writebackRow + 1);
        cutErrorBuffer[s].Data()[writebackRow] = 0xFFFFFFFFu;
    }

    thinCapTotalClusters += clusterCount;
    thinCapMaxPerAS = clusterCount > thinCapMaxPerAS ? clusterCount : thinCapMaxPerAS;

    // render帧读poolCount>0⟺喂数buffer已按含本模型的规模就位——
    // push前帧看到的poolCount=旧值，buffer按新规模超配=安全；push后Rewrite覆盖全部池（含本模型）
    const uint64_t refBytes = (uint64_t)thinCapRegionCursor * 8;
    const uint64_t modelCountNew = naniteManager->GetRTCardCount();     // 含本模型（注册已完成）
    for(uint32_t s = 0; s < FRAMES_IN_FLIGHT; s++)
    {
        thinCapRefBuffer[s].Reserve(refBytes);
        thinCapInfoBuffer[s].Reserve(modelCountNew);
        thinCapDstBuffer[s].Reserve(modelCountNew);
        thinCapSizeBuffer[s].Reserve(modelCountNew);
    }
    // scratch按(Σ,max)host查询扩容（build共享scratch；帧槽双份=在飞隔离）。
    // maxASCount=批量模型数（与build同count——VUID-12300实证：per-AS形状查询的scratch<批量build所需）
    {
        uint64_t scratchNeeded = 0;
        backend->QueryClusterBottomLevelBuildSizeNV(thinCapTotalClusters, thinCapMaxPerAS, &scratchNeeded, naniteManager->GetRTCardCount());
        thinCapScratch[0].Reserve(scratchNeeded ? scratchNeeded : 256);
        for(uint32_t s = 1; s < FRAMES_IN_FLIGHT; s++)
            thinCapScratch[s].Reserve(thinCapScratch[0].Capacity());
    }

    RewriteThinCapStatics();

    // REGION_BASES表追加（u32×模型数；行号=writebackRow=卡下标——显式字段化非循环下标）
    thinCapRegionBases.Reserve(writebackRow + 1);
    thinCapRegionBases.Data()[writebackRow] = refRegionBase;

    // 全局地址表追加（grow-on-upload。退役保活预埋=步2起traversal在飞读，重建换血即
    // 地址源=clasp资源（EXPLICIT固定stride，与装配序同序）
    clasAddressTable.Reserve(clusterBase + clusterCount);
    for(uint32_t i = 0; i < clusterCount; i++)
        clasAddressTable.Data()[clusterBase + i] = clasp->GetClusterAddress(i);

    // 页→簇基表追加（u32×本模型页数；页簇基=clusterBase+页首簇偏移——naniteClusterRefs序=地址表序）
    {
        const uint32_t pageBase = naniteManager->GetModelPageBase(model);
        clasPageClusterBases.Reserve(pageBase + model->GetNanitePageCount());
        std::vector<uint32_t> seen(model->GetNanitePageCount(), 0xFFFFFFFFu);
        for(uint32_t i = 0; i < model->GetNaniteClusterRefCount(); i++)
        {
            const auto& ref = model->GetNaniteClusterRef(i);
            if(seen[ref.where.pageIndex] == 0xFFFFFFFFu)
            {
                seen[ref.where.pageIndex] = 1;
                clasPageClusterBases.Data()[pageBase + ref.where.pageIndex] = clusterBase + i;
            }
        }
    }
    // 簇分配器已随账本统一刀迁RNM（RegisterRTCard内单调分配）

    ENGINE_LOG_INFO("[CLAS] model pool: {} clusters, {}KB (thin cap {}KB x2 slots; cumulative {} pools {} clusters, {}KB)",
        clusterCount, (uint32_t)(poolBytes / 1024),
        (uint32_t)(halfBytes / 1024),
        naniteManager->GetRTCardCount(), naniteManager->GetGlobalClusterCount(), (uint32_t)(clasTotalBytes / 1024));
}

void RenderRayTraceManager::PrepareRayTracePass()
{
    ENGINE_TIME_SCOPE(RenderRayTraceManager::PrepareRayTracePass);

    // 遍历场景，获取光追实例信息（TLAS构建由RDG的TLASUpdatePass在Execute期一步完成）
    instances.clear();
    // v2记录行staging——行0哨兵恒驻（cluster legacy分流），摊平行段按收集序从行1起
    recordRows.clear();     // ★哨兵播种已退役
    std::vector<uint32_t> modelRows;    // 实例→回写表行旁表（GPU patch CS索引源；0xFFFFFFFF=非薄顶盖）
    auto rendererComponents = EngineContext::World()->GetActiveScene()->GetComponents<MeshRendererComponent>();     // 场景物体
    for(auto component : rendererComponents) component->CollectAccelerationStructureInstance(instances, recordRows, modelRows);

    // 旁表上传（帧槽grow-on-upload；同槽纪律：帧N写→帧N的GPU patch读，N+2重写时fence已过）
    const uint32_t collectSlot = EngineContext::ThreadPool()->ThreadFrameIndex();
    if(!modelRows.empty())
    {
        thinCapModelRowBuffer[collectSlot].Reserve(modelRows.size());
        thinCapModelRowBuffer[collectSlot].SetData(modelRows.data(), modelRows.size());
    }

    // 超容截断（暂不支持扩容重建）：被截段的SBT record保持0xFF哨兵=legacy退化，不崩
    if(recordRows.size() > rtRecordCapacity)
    {
        ENGINE_LOG_WARN("RT record rows ({}) exceed capacity ({}), tail sections degraded to legacy path", recordRows.size(), rtRecordCapacity);
        recordRows.resize(rtRecordCapacity);
    }

    // 行数据双投：①query形态读源（记录表buffer整表重写，哨兵行0随行）②pipeline形态（各注册管线SBT payload散射）
    // CPU写GPU读与instance buffer同模式：提交前完成
    memcpy(recordRowBuffer->Map(), recordRows.data(), recordRows.size() * sizeof(RTRecordRow));
    for(auto& pipeline : rayTracingPipelines)
        pipeline->UpdateHitRecordPayload(recordRows.data(), (uint32_t)recordRows.size());
}

// 薄顶盖批量build装配收拢一处（原TLASUpdatePass pass① lambda裸装配搬入——字段全本类帧态，
// 批量API形态=一命令组全部模型；两槽位参数直取（slot=FIF槽buffer组/poolHalf=池半区乒乓位，
// tick换算归调用方），TLAS pass lambda只余委托）
void RenderRayTraceManager::RecordClusterBlasBuild(RHICommandListRef command, uint32_t slot, uint32_t poolHalf)
{
    const uint32_t modelCount = EngineContext::Render()->GetNaniteManager()->GetRTCardCount();
    if(modelCount == 0) return;

    RHIClusterBottomLevelBuildInfoNV buildInfo = {};
    buildInfo.infoBuffer = thinCapInfoBuffer[slot].GetBuffer();
    buildInfo.dstAddressBuffer = thinCapDstBuffer[slot].GetBuffer();
    buildInfo.dstSizeBuffer = thinCapSizeBuffer[slot].GetBuffer();
    buildInfo.scratch = thinCapScratch[slot].GetBuffer();
    buildInfo.modelCount = modelCount;
    buildInfo.maxClustersPerAS = thinCapMaxPerAS;
    buildInfo.totalClustersMax = thinCapTotalClusters;
    buildInfo.useImplicit = 1u;     // ★目的地选择权交还驱动（EXPLICIT同址二次重建=621.40产出废数据）
    buildInfo.implicitPoolBuffer = thinCapPoolBuffer;
    buildInfo.implicitPoolAddressOffset = (uint64_t)slot * ThinCapSlotBytes()
                                        + (uint64_t)(poolHalf & 1u) * (ThinCapSlotBytes() / 2);
    command->BuildClusterBottomLevelStructuresNV(buildInfo);
}

// 喂数buffer静态字段全量重写（模型追加/grow后）：info块{count=0,stride=8,ref区地址}+dst地址+size值。
// count重写为0=grow拷贝的陈计数归零；运行期count由traversal writer线程DFS前自复位（单线程写单模型count，
// 帧槽fence保上帧build读毕——零reset机制）
void RenderRayTraceManager::RewriteThinCapStatics()
{
    auto backend = EngineContext::RHI();
    std::vector<RenderNaniteManager::RTCardView> cards;
    const uint32_t modelCount = EngineContext::Render()->GetNaniteManager()->GetRTCardViews(cards);
    for(uint32_t s = 0; s < FRAMES_IN_FLIGHT; s++)
    {
        if(!thinCapInfoBuffer[s].Valid()) continue;
        for(uint32_t c = 0; c < modelCount; c++)
        {
            auto& view = cards[c];
            const uint32_t row = view.writebackRow;         // 缓冲行=卡下标（显式字段化非循环下标）
            uint8_t* info = thinCapInfoBuffer[s].Data() + (uint64_t)row * 16;
            *(uint32_t*)(info + 0) = 0;                     // clusterReferencesCount（traversal原子append目标）
            *(uint32_t*)(info + 4) = 8;                     // clusterReferencesStride（uvec2条目）
            *(uint64_t*)(info + 8) = thinCapRefBuffer[s].GetBuffer()->GetAddress()
                                    + (uint64_t)view.refRegionBase * 8;    // clusterReferences（区域绝对地址）
            // dst/size行源=Model目的地盒的cblas资源（占位地址+carve尺寸随资源走；墓碑卡model=null→零值）
            RHIClusterBottomLevelStructureRef cbls = view.model ? view.model->GetClusterBottomLevel(s) : nullptr;
            thinCapDstBuffer[s].Data()[row] = cbls ? cbls->GetAddress() : 0;
            thinCapSizeBuffer[s].Data()[row] = cbls ? (uint32_t)cbls->GetSize() : 0;
        }
    }
}
