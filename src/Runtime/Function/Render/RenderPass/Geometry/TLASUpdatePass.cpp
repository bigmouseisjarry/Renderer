#include "TLASUpdatePass.h"

#include "Function/Global/EngineContext.h"
#include "Function/Render/RenderSystem/RenderSystem.h"
#include "Function/Render/RHI/RHICommandList.h"
#include "Function/Render/RenderPass/Geometry/PrimitiveCullPass.h"   // ★12-16票据化刀：派发上界查询口（GetPrimitiveInstanceCount，ClusterCullPass同款）

// 薄顶盖build并入本pass——TLAS实例只装薄顶盖常量地址（TLAS的
//   implementation detail），下游唯一依赖=本pass信号（BL build先、TLAS build后，同命令流程序序
//   天然有序）。原独立NaniteThinCapPass（q1）形态的两写者记账（TLAS边+池边两条消费边×14站点）在
//   HEFT调度瞬态期暴露跨队列竞态窗（启动期阴影/反射闪动f——
//   合并=按构造消灭"谁等薄顶盖build"整类bug。当年拆出的病根是"合并态漏声明refs依赖"，
//   非合并本身——本形态显式声明refs/infos的NoDescriptor AS读边（traversal q1→本pass q0跨队列）。
//
// barrier-only形态退役，转正式compute pass——
//   ①BL build IMPLICIT模式（驱动在池槽半区双sub-arena内自选子址，产出可遍历性经四格矩阵+64帧仪器实测）
//   ②GPU链地址回流（UE AllocateBLASCS缩水版）：patch CS读本帧槽回写表→覆写TLAS实例buffer的
//     blasReference字段→TLAS build同流消费。CPU零地址知识（烙死占位地址提交前必被覆写）——
//     十三幕"IMPLICIT预烙实例地址悬空"死因正面修复；EXPLICIT同址二次重建=621.40产出废数据（驱动bug）。
//
// 单pass五步（①BL build→②手工全局屏障→③patch→④手工全局屏障
//   →⑤TLAS build）拆为三个RDG pass——两发手工BufferBarrier({nullptr,...})全局屏障退役，屏障改由
//   RDG边提供（VulkanRHI的buffer==nullptr全局屏障路径随之删除）：
//   · ①→②边=回写表（pass1 AS态写[build侧效，srcStage=AS_BUILD]→patch SRV读[dstStage=COMPUTE]）
//     =手工屏障②精确等价；
//   · ②→③边=实例buffer（patch UAV写→TLAS build AS读[srcStage=COMPUTE dstStage=AS_BUILD]）
//     =手工屏障④精确等价；
//   · 三pass同为RayTracingPass→同队列q0；RDG覆盖前沿（审计③模型）
//     值+stage类双覆盖由各边状态对天然保证。
//   WriteAccelerationStructure(writebackNode)=build侧效写的AS态声明（state仅是stage/access域载体）。

void TLASUpdatePass::Init()
{
    auto backend = EngineContext::RHI();

    computeShader = Shader(EngineContext::File()->ShaderPath() + "Geometry/tlas_update/instance_blas_patch.comp.spv", SHADER_FREQUENCY_COMPUTE);

    // set2全域 + push constant（b121=回写表 b122=实例buffer b123=旁表——三槽patch专属）
    RHIRootSignatureInfo rootSignatureInfo;
    rootSignatureInfo.AddEntry(EngineContext::RenderResource()->GetSet2RootSignature()->GetInfo())
                     .AddPushConstant({4, SHADER_FREQUENCY_COMPUTE});   // instanceCount
    rootSignature = backend->CreateRootSignature(rootSignatureInfo);

    RHIComputePipelineInfo pipelineInfo = {};
    pipelineInfo.rootSignature = rootSignature;
    pipelineInfo.computeShader = computeShader.shader;
    computePipeline = backend->CreateComputePipeline(pipelineInfo);

    // ——RT切割两CS（12-05刀b：薄顶盖喂数生产者自traversal接任，UE误差/遍历分CS结构；
    //   ★12-16票据化刀：入口迁C层RT视图票据窗）——
    // 误差CS：set0(CAMERA)+set1(B账本池)+set2(票据窗/注册表/误差行)+push{2f}——与traversal同款三set组合
    cutErrorShader = Shader(EngineContext::File()->ShaderPath() + "Geometry/tlas_update/rt_cut_error.comp.spv", SHADER_FREQUENCY_COMPUTE);
    RHIRootSignatureInfo cutErrorRSInfo;
    cutErrorRSInfo.AddEntry(EngineContext::RenderResource()->GetPerFrameRootSignature()->GetInfo())
                  .AddEntry(EngineContext::RenderResource()->GetBindlessRootSignature()->GetInfo())
                  .AddEntry(EngineContext::RenderResource()->GetSet2RootSignature()->GetInfo())
                  .AddPushConstant({12, SHADER_FREQUENCY_COMPUTE});   // {viewId,maxPixelsPerEdge,screenHeight}（★viewId从push给出=cluster_cull消费端惯例，期3行号漂移零重编）
    cutErrorRootSignature = backend->CreateRootSignature(cutErrorRSInfo);
    RHIComputePipelineInfo cutErrorPipelineInfo = {};
    cutErrorPipelineInfo.rootSignature = cutErrorRootSignature;
    cutErrorPipelineInfo.computeShader = cutErrorShader.shader;
    cutErrorPipeline = backend->CreateComputePipeline(cutErrorPipelineInfo);

    // 走树CS：per-frame(占位)+bindless(PRIMITIVES=rtCard/钥匙1)+set2——票据→A行走树；
    //   门全是资产空间误差比较（误差已前置误差CS），零相机零变换；push={viewId}（消费端惯例）
    cutShader = Shader(EngineContext::File()->ShaderPath() + "Geometry/tlas_update/rt_cut.comp.spv", SHADER_FREQUENCY_COMPUTE);
    RHIRootSignatureInfo cutRSInfo;
    cutRSInfo.AddEntry(EngineContext::RenderResource()->GetPerFrameRootSignature()->GetInfo())
             .AddEntry(EngineContext::RenderResource()->GetBindlessRootSignature()->GetInfo())
             .AddEntry(EngineContext::RenderResource()->GetSet2RootSignature()->GetInfo())
             .AddPushConstant({4, SHADER_FREQUENCY_COMPUTE});   // {viewId}
    cutRootSignature = backend->CreateRootSignature(cutRSInfo);
    RHIComputePipelineInfo cutPipelineInfo = {};
    cutPipelineInfo.rootSignature = cutRootSignature;
    cutPipelineInfo.computeShader = cutShader.shader;
    cutPipeline = backend->CreateComputePipeline(cutPipelineInfo);
}

void TLASUpdatePass::Build(RDGBuilder& builder)
{
    if(!IsEnabled()) return;    // 禁用时RT pass的Dependency按无效句柄跳过，读到的将是上一帧的TLAS

    auto rayTraceManager = EngineContext::Render()->GetRayTraceManager();
    uint32_t slot = EngineContext::CurrentFrameIndex();     // Build期主线程单线程
    // ★池半区槽位（12-16语义归位刀，原buildOrdinal序数传参）：两层双缓冲=tick低两位正交分解——
    //   slot=bit0（FIF槽相位） poolHalf=bit1（槽内半区相位）；换算归拥有tick的调用方（原序数跨函数
    //   边界只剩&1消费=语义越界）——Build期捕获（Execute期tick可能已跨帧）
    const uint32_t poolHalf = (EngineContext::GetCurretTick() / 2) & 1;

    auto tlas = rayTraceManager->GetTLAS(slot);

    RDGBufferHandle storage = builder.GetOrCreateBuffer("TLAS Storage")
        .AccelerationStructure(tlas, RESOURCE_STATE_ACCELERATION_STRUCTURE)     // storage由tlas自取+挂句柄（消费pass的set2 b108描述符源）
        .Finish();

    auto instances = rayTraceManager->GetInstances();

    // refs/infos节点首注随12-05刀b生产者移交本pass（原traversal首注+写边注册）——
    //   GetOrCreate直取（本文件pass⓪b walk写→pass①build读同链，时序由pass序保证）。
    //   池子已Init起步即建满（stub纪律同款）
    RDGBufferHandle thinCapRefs = builder.GetOrCreateBuffer("Nanite Thin Cap Refs")
        .Import(rayTraceManager->GetNaniteThinCapRefBuffer(slot), RESOURCE_STATE_SHADER_RESOURCE)
        .Finish();
    RDGBufferHandle thinCapInfos = builder.GetOrCreateBuffer("Nanite Thin Cap Infos")
        .Import(rayTraceManager->GetNaniteThinCapInfoBuffer(slot), RESOURCE_STATE_SHADER_RESOURCE)
        .Finish();
    RDGBufferHandle thinCapPool = builder.GetOrCreateBuffer("Nanite Thin Cap Pool")
        .Import(rayTraceManager->GetNaniteThinCapPoolBuffer(), RESOURCE_STATE_ACCELERATION_STRUCTURE)
        .Finish();

    // IMPLICIT转正三节点（patch CS绑定源）。跨槽声明态=无边界屏障（跨帧由槽fence/registry种子承担）；
    //   帧内依赖（build侧效写→patch读→TLAS读）由三pass的RDG边提供（见顶部
    RDGBufferHandle writebackNode = builder.GetOrCreateBuffer("Nanite Thin Cap Dst")
        .Import(rayTraceManager->GetNaniteThinCapDstBuffer(slot), RESOURCE_STATE_SHADER_RESOURCE)
        .Finish();
    RDGBufferHandle modelRowNode = builder.GetOrCreateBuffer("Nanite Thin Cap Model Rows")
        .Import(rayTraceManager->GetNaniteThinCapModelRowBuffer(slot), RESOURCE_STATE_SHADER_RESOURCE)
        .Finish();
    RDGBufferHandle instanceBufferNode = builder.GetOrCreateBuffer("TLAS Instance Buffer")
        .Import(tlas->GetInstanceBuffer(), RESOURCE_STATE_UNORDERED_ACCESS)
        .Finish();

    // ---- pass⓪：RT切割（12-05刀b：薄顶盖喂数生产者自traversal接任——UE误差/遍历分CS结构）----
    // ⓪a误差CS（一线程一票据：分类+双投影+钳档→atomicMin卡误差行）→ ⓪b走树CS（一线程一票据+errors原子
    //   交换认领：reference门DFS→REFS append）→ pass①build消费。三段同为RayTracingPass型=同队列q0，
    //   RDG边=屏障：⓪a→⓪b=误差行ReadWrite边；⓪b→①=refs/infos写→AS读边（原traversal→build同款语义）。
    // ★12-16票据化刀：原cutReady CPU守卫退役（hierarchy!=nullptr=stub纪律恒真死代码；cutCardCount=0
    //   零卡窗口期由票据链GPU真值守卫兜底——ticketCount[RT视图]=0→两CS线程全早退，绑定全stub非空零访问）
    auto naniteManager = EngineContext::Render()->GetNaniteManager();

    // ★12-16票据化刀：派发上界=C层primitiveInstanceCount（CPU基线；GPU真值=meta.ticketCount[RT视图]守卫）
    //   ——ClusterCullPass同款查询口；Build期取值（Execute零fresh manager读=exit3案纪律，primitiveInstanceCount
    //   由C层CPU每帧烙定同款Build期捕获）
    uint32_t primitiveInstanceCount = 0;
    {
        auto primitiveCullPass = std::dynamic_pointer_cast<PrimitiveCullPass>(EngineContext::Render()->GetPasses()[PRIMITIVE_CULL_PASS]);
        if(primitiveCullPass) primitiveInstanceCount = primitiveCullPass->GetPrimitiveInstanceCount(slot);
    }

    RDGBufferHandle cutErrorNode = builder.GetOrCreateBuffer("RT Cut Errors")
        .Import(rayTraceManager->GetRTCutErrorBuffer(slot), RESOURCE_STATE_UNORDERED_ACCESS)
        .Finish();
    // ★12-16票据化刀：C层产出三件+视图注册表（GetOrCreateBuffer+Import双声明收敛——ClusterCullPass
    //   同款惯例；边=写者(C层instance_cull)→读者(本切割链)，跨队列同步由RDG边承担）
    //   ★Import稳态契约：同节点多Import方必须声明同一initState——镜像C层写者的UA声明
    auto primitiveCullPass = std::dynamic_pointer_cast<PrimitiveCullPass>(EngineContext::Render()->GetPasses()[PRIMITIVE_CULL_PASS]);
    RDGBufferHandle cutTickets = builder.GetOrCreateBuffer("Cull Tickets")
        .Import(primitiveCullPass ? primitiveCullPass->GetTicketBuffer(slot) : nullptr, RESOURCE_STATE_UNORDERED_ACCESS)
        .Finish();
    RDGBufferHandle cutMeta = builder.GetOrCreateBuffer("Cull Meta")
        .Import(primitiveCullPass ? primitiveCullPass->GetMetaBuffer(slot) : nullptr, RESOURCE_STATE_UNORDERED_ACCESS)
        .Finish();
    RDGBufferHandle cutViewRegistry = builder.GetOrCreateBuffer("View Registry")
        .Import(EngineContext::RenderResource()->GetViewRegistryBuffer(slot), RESOURCE_STATE_SHADER_RESOURCE)
        .Finish();
    RDGBufferHandle cutAssetTable = builder.GetOrCreateBuffer("Nanite Asset Table")
        .Import(naniteManager->GetAssetTableBuffer(), RESOURCE_STATE_SHADER_RESOURCE)
        .Finish();
    RDGBufferHandle cutPages = builder.GetBuffer("Nanite Pages");
    RDGBufferHandle cutNodes = builder.GetBuffer("Nanite Hierarchy Nodes");
    RDGBufferHandle cutAttached = builder.GetBuffer("Nanite Hierarchy Attached");
    // CLAS桥表+喂数三节点=本pass GetOrCreate首注（12-05刀b生产者移交——原traversal首注的
    // "读者先于写者注册"时序约束随移交消失：walk写→build读同链，时序由本文件pass序保证）
    RDGBufferHandle cutClasAddresses = builder.GetOrCreateBuffer("Nanite CLAS Addresses")
        .Import(rayTraceManager->GetCLASAddressTable(), RESOURCE_STATE_SHADER_RESOURCE)
        .Finish();
    RDGBufferHandle cutClasPageBases = builder.GetOrCreateBuffer("Nanite CLAS Page Bases")
        .Import(rayTraceManager->GetCLASPageClusterBases(), RESOURCE_STATE_SHADER_RESOURCE)
        .Finish();
    RDGBufferHandle cutRegionBases = builder.GetOrCreateBuffer("Nanite Thin Cap Region Bases")
        .Import(rayTraceManager->GetThinCapRegionBases(), RESOURCE_STATE_SHADER_RESOURCE)
        .Finish();
    RDGBufferHandle cutRefs = builder.GetBuffer("Nanite Thin Cap Refs");       // Build头已首注（勿重复Import）
    RDGBufferHandle cutInfos = builder.GetBuffer("Nanite Thin Cap Infos");

    Extent2D cutExtent = EngineContext::Render()->GetWindowsExtent();

    // ---- pass⓪a：RT切割误差（一线程一票据——UE CalculateReferenceErrorCS语义对齐；
    //      GPU真值守卫=meta.ticketCount[RT视图]，派发上界=C层primitiveInstanceCount）----
    builder.CreateRayTracingPass(GetName() + " RT Cut Error")
        .RootSignature(cutErrorRootSignature)
        .Shaders({cutErrorShader.shader})
        .ReadWrite(2, SET2_BINDING_RT_CUT_ERRORS, 0, cutErrorNode)
        .Read(2, SET2_BINDING_CULL_TICKETS, 0, cutTickets)           // ★12-16：票据源（原RT_CUT_REG_RANGES退役）
        .Read(2, SET2_BINDING_CULL_META, 0, cutMeta)                 // ticketCount[RT视图]守卫
        .Read(2, SET2_BINDING_VIEW_REGISTRY, 0, cutViewRegistry)     // 票据窗分址=行内烙定
        .Execute([this, instanceCnt = primitiveInstanceCount, extent = cutExtent](RDGPassContext context)
        {
            if(instanceCnt == 0) return;
            RHICommandListRef command = context.command;
            command->SetComputePipeline(cutErrorPipeline);
            command->BindDescriptorSet(EngineContext::RenderResource()->GetPerFrameDescriptorSet(), 0);
            command->BindDescriptorSet(EngineContext::RenderResource()->GetPoolDescriptorSet(), 1);
            command->BindDescriptorSet(context.descriptors[2], 2);
            struct { uint32_t viewId; float maxPixelsPerEdge; float screenHeight; } setting = {};
            setting.viewId = RT_CULL_VIEW_ID;                // ★期2：RT视图=注册表行1（C++侧单一事实源；期3漂移改此一处）
            setting.maxPixelsPerEdge = 1.0f;                 // 与traversal同源同值
            setting.screenHeight = float(extent.height);
            command->PushConstants(&setting, sizeof(setting), SHADER_FREQUENCY_COMPUTE);
            command->Dispatch(Math::CeilDivide(instanceCnt, 64u), 1, 1);
        });

    // ---- pass⓪b：RT切割走树（一线程一票据+errors原子交换认领去重——reference门零投影零相机）----
    builder.CreateRayTracingPass(GetName() + " RT Cut")
        .RootSignature(cutRootSignature)
        .Shaders({cutShader.shader})
        .ReadWrite(2, SET2_BINDING_RT_CUT_ERRORS, 0, cutErrorNode)               // 交换=认领+自净（ReadWrite边=⓪a→⓪b屏障）
        .ReadWrite(2, SET2_BINDING_NANITE_THIN_CAP_REFS, 0, cutRefs)             // append（→①的AS读边载体）
        .ReadWrite(2, SET2_BINDING_NANITE_THIN_CAP_INFOS, 0, cutInfos)           // count自复位+原子append
        .Read(2, SET2_BINDING_CULL_TICKETS, 0, cutTickets)                       // ★12-16：票据源（原RT_CUT_DESCRIPTORS/ROOTS退役）
        .Read(2, SET2_BINDING_CULL_META, 0, cutMeta)                             // ticketCount[RT视图]守卫
        .Read(2, SET2_BINDING_VIEW_REGISTRY, 0, cutViewRegistry)                 // 票据窗分址
        .Read(2, SET2_BINDING_NANITE_ASSET_TABLE, 0, cutAssetTable)              // 根种子=资产行（A行.naniteResourceEntry寻址）
        .Read(2, SET2_BINDING_NANITE_HIERARCHY_NODES, 0, cutNodes)
        .Read(2, SET2_BINDING_NANITE_HIERARCHY_ATTACHED, 0, cutAttached)
        .Read(2, SET2_BINDING_NANITE_PAGES, 0, cutPages)
        .Read(2, SET2_BINDING_NANITE_CLAS_ADDRESSES, 0, cutClasAddresses)
        .Read(2, SET2_BINDING_NANITE_CLAS_PAGE_BASES, 0, cutClasPageBases)
        .Read(2, SET2_BINDING_NANITE_THIN_CAP_REGION_BASES, 0, cutRegionBases)
        .Execute([this, instanceCnt = primitiveInstanceCount](RDGPassContext context)
        {
            if(instanceCnt == 0) return;
            RHICommandListRef command = context.command;
            command->SetComputePipeline(cutPipeline);
            command->BindDescriptorSet(EngineContext::RenderResource()->GetPerFrameDescriptorSet(), 0);
            command->BindDescriptorSet(EngineContext::RenderResource()->GetPoolDescriptorSet(), 1);
            command->BindDescriptorSet(context.descriptors[2], 2);
            uint32_t cutViewId = RT_CULL_VIEW_ID;            // ★期2：RT视图=注册表行1（push给出，cluster_cull消费端惯例）
            command->PushConstants(&cutViewId, sizeof(cutViewId), SHADER_FREQUENCY_COMPUTE);
            command->Dispatch(Math::CeilDivide(instanceCnt, 64u), 1, 1);
        });

    // ---- pass①：薄顶盖BL build（IMPLICIT；build侧效写回写表=AS态声明，屏障由①→②边提供）----
    // 字段装配收拢进manager::RecordClusterBlasBuild——lambda只余委托（捕获集=shared_ptr+值，
    // 无引用捕获；空池guard在收拢函数内部）
    builder.CreateRayTracingPass(GetName() + " Thin Cap Build")
        .WriteAccelerationStructure(thinCapPool)
        .ReadAccelerationStructure(thinCapInfos)
        .ReadAccelerationStructure(thinCapRefs)
        .WriteAccelerationStructure(writebackNode)      // build侧效写回写表（AS态=AS_BUILD stage域载体）
        .Execute([rayTraceManager, poolHalf](RDGPassContext context)
        {
            RHICommandListRef command = context.command;
            const uint32_t executeSlot = EngineContext::ThreadPool()->ThreadFrameIndex();   // 11-27约定：Execute内部槽位用ThreadFrameIndex()
            rayTraceManager->RecordClusterBlasBuild(command, executeSlot, poolHalf);
        });

    // ---- pass②：实例patch（回写地址→实例引用字段；其q1读wait由②边状态对天然携带TRANSFER）----
    builder.CreateRayTracingPass(GetName() + " Instance Patch")
        .RootSignature(rootSignature)
        .Shaders({computeShader.shader})
        .Read(2, SET2_BINDING_THIN_CAP_WRITEBACK, 0, writebackNode)          // 回写表（IMPLICIT驱动回写的本帧产出地址）
        .Read(2, SET2_BINDING_INSTANCE_MODEL_ROWS, 0, modelRowNode)          // 实例→行旁表（0xFFFFFFFF=非薄顶盖跳过）
        .ReadWrite(2, SET2_BINDING_TLAS_INSTANCE_BUFFER, 0, instanceBufferNode)   // 覆写实例引用字段
        .Execute([this, instances](RDGPassContext context)
        {
            if(instances.empty()) return;
            RHICommandListRef command = context.command;
            command->SetComputePipeline(computePipeline);
            command->BindDescriptorSet(context.descriptors[2], 2);
            uint32_t instanceCount = (uint32_t)instances.size();
            command->PushConstants(&instanceCount, sizeof(instanceCount), SHADER_FREQUENCY_COMPUTE);
            command->Dispatch(Math::CeilDivide(instanceCount, 64u), 1, 1);
        });

    // ---- pass③：TLAS build（instanceBuffer的AS读声明=④边载体；恒BUILD录制）----
    builder.CreateRayTracingPass(GetName() + " Build")
        .WriteAccelerationStructure(storage)
        .ReadAccelerationStructure(instanceBufferNode)   // patch UAV写→TLAS build AS读（本边=手工屏障④的RDG等价）
        .Execute([tlas, instances](RDGPassContext context)
        {
            context.command->BuildTopLevelAccelerationStructure(tlas, instances);
        });
}
