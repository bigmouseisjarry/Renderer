#include "RenderSystem.h"
#include "Function/Global/Definations.h"
#include "Function/Global/EngineContext.h"
#include "Function/Global/EngineThreadPool.h"
#include "Function/Render/RDG/RDGBuilder.h"
#include "Function/Render/RenderPass/Geometry/EmitDrawPass.h"
#include "Function/Render/RenderPass/Lighting/ClusterLightingPass.h"
#include "Function/Render/RenderPass/IBLPass.h"
#include "Function/Render/RenderPass/Raster/DepthPass.h"
#include "Function/Render/RenderPass/ClipmapPass.h"
#include "Function/Render/RenderPass/Raster/GBufferPass.h"
#include "Function/Render/RenderPass/Raster/SkyPass.h"
#include "Function/Render/RenderPass/Lighting/ReprojectionPass.h"
#include "Function/Render/RenderPass/Lighting/DeferredLightingPass.h"
#include "Function/Render/RenderPass/Lighting/SSSRPass.h"
#include "Function/Render/RenderPass/VolumetricFogPass.h"
#include "Function/Render/RenderPass/ReSTIRDIPass.h"
#include "Function/Render/RenderPass/Lighting/ReSTIRGIPass.h"
#include "Function/Render/RenderPass/SVGFPass.h"
#include "Function/Render/RenderPass/Lighting/NRDPass.h"
#include "Function/Render/RenderPass/Post/ForwardPass.h"
#include "Function/Render/RenderPass/ClipmapVisualizePass.h"
#include "Function/Render/RenderPass/BloomPass.h"
#include "Function/Render/RenderPass/Post/FXAAPass.h"
#include "Function/Render/RenderPass/Post/TAAPass.h"
#include "Function/Render/RenderPass/Post/ExposurePass.h"
#include "Function/Render/RenderPass/Post/PostProcessingPass.h"
#include "Function/Render/RenderPass/RayTracingBasePass.h"
#include "Function/Render/RenderPass/PathTracingPass.h"
#include "Function/Render/RenderPass/Post/GizmoPass.h"
#include "Function/Render/RenderPass/Post/EditorUIPass.h"
#include "Function/Render/RenderPass/TestTrianglePass.h"
#include "Function/Render/RenderPass/Geometry/TLASUpdatePass.h"
#include "Function/Render/RenderPass/Geometry/ClusterCullPass.h"
#include "Function/Render/RenderPass/Geometry/PrimitiveCullPass.h"
#include "Function/Render/RenderPass/Post/PresentPass.h"
#include "Function/Render/RenderPass/RenderPass.h"
#include <memory>
#include <set>

void RenderSystem::InitSDL()
{
    // TODO:后续加入SDL_INIT_AUDIO
    // DPI感知经renderer.manifest声明（12-07：SDL3 3.4+已删WINDOWS_DPI系列hint=应用自理，走清单嵌入）
    SDL_Init(SDL_INIT_VIDEO);
    window = SDL_CreateWindow("Toy Renderer", WINDOW_EXTENT.width, WINDOW_EXTENT.height, SDL_WINDOW_VULKAN);
}

void RenderSystem::DestroySDL()
{
    SDL_DestroyWindow(window);
    SDL_Quit();
}

void RenderSystem::Init() 
{ 
    EngineContext::RHI()->InitImGui(window);

    lightManager = std::make_shared<RenderLightManager>();
    meshManager = std::make_shared<RenderMeshManager>();
    naniteManager = std::make_shared<RenderNaniteManager>();
    rayTraceManager = std::make_shared<RenderRayTraceManager>();
    lightManager->Init();
    meshManager->Init();
    naniteManager->Init();
    rayTraceManager->Init();

    InitBaseResource(); 
    InitPasses();  
}

void RenderSystem::InitBaseResource()
{
    backend       = EngineContext::RHI();
    surface       = backend->CreateSurface(window);
    queue         = backend->GetQueue({ QUEUE_TYPE_GRAPHICS, 0 });
    swapchain     = backend->CreateSwapChain({ surface, queue, FRAMES_IN_FLIGHT, surface->GetExetent(), COLOR_FORMAT });

    // 队列调度配置：编译器与帧槽预建共用同一份（QueryConfiguredQueues按它枚举，保证slot下标与all_queues对齐）
    QueueScheduleConfig queueCfg{};
    queueCfg.enable_graphic_queues = 1;
    queueCfg.enable_async_compute_queues = 1;    // 轮8+——转正验收补多队列形态（FrameDump/syncval/GPU-AV）
    queueCfg.enable_copy_queues = 0;
    queueCfg.enable_debug_output = false;

    // 渲染查询（GPU侧逐pass统计）无任何enable时置空不创建。
    // 查询池按(帧槽,队列)二维分区——队列数须与QueryConfiguredQueues一致（多队列各流索引都从0起）
    RHIRenderQueryInfo queryInfo{};
    queryInfo.enable_gpu_timing = true;             // 逐pass GPU时间戳（输出节流：前2次+每30次回读1行）
    queryInfo.timing_slot_count = FRAMES_IN_FLIGHT;
    queryInfo.timing_queue_count = static_cast<uint32_t>(QueueSchedule::QueryConfiguredQueues(queueCfg).size());
    queryInfo.timing_queries_per_queue = 256;       // 每队列子区间打点上限（须≥该队列每帧pass数）
    renderQuery = backend->CreateRenderQuery(queryInfo);

    for (uint32_t i = 0; i < FRAMES_IN_FLIGHT; i++)
    {
        perFrameCommonResources[i].startSemaphore = backend->CreateSemaphore(false);
        perFrameCommonResources[i].finishSemaphore = backend->CreateSemaphore(false);
        perFrameCommonResources[i].fence = backend->CreateFence(true);

        EnsureQueueFrameSlots(perFrameCommonResources[i], queueCfg);
        for (RDGQueueFrameSlot& slot : perFrameCommonResources[i].queueSlots)
            slot.timeline = backend->CreateSemaphore(true);         // 每队列一条时间线，value由Phase 8逐帧推进

        ExecutionReorderConfig reorderConfig{};
        reorderConfig.enable_cache_opt = true;
        reorderConfig.enable_lifetime_opt = false;
        reorderConfig.max_attraction_distance = 10;
        reorderConfig.min_affinity_score = 0.3;


        PassBindingConfig passBindingConfig{};
        passBindingConfig.enable_debug_output = false;      // 排查时与barrier输出一起开：可见每pass描述符写入时机（12-07透光案排查毕已还原）

        BarrierGenerationConfig barrierGenerationConfig{};
        barrierGenerationConfig.enable_debug_output = false;      // 诊断期曾开(日志税~2000行/帧)，还原

        CommandRecordingConfig commandRecordingConfig{};
        commandRecordingConfig.enable_debug_markers = true;
        commandRecordingConfig.enable_debug_output = false;        // 11-27 episode取证三轮毕——还原false
        commandRecordingConfig.enable_gpu_timing = true;            // 刀3步2立方体实验测量
        commandRecordingConfig.chunk_count = 3;     // ANY池worker(2) + 主线程(1)——亦是每队列预建命令流数
        rdgCompilers[i] = std::make_shared<RDGCompiler>(crossFrameRegistry, renderQuery, queueCfg, reorderConfig, passBindingConfig, barrierGenerationConfig, commandRecordingConfig);
    }
}

void RenderSystem::EnsureQueueFrameSlots(PerFrameCommonResource& resource, const QueueScheduleConfig& config)
{
    if (!resource.queueSlots.empty()) return;      // config静态，每槽一次性建齐

    static constexpr uint32_t QUEUE_CHUNK_BUDGET = 3;   // 与CommandRecordingConfig::chunk_count保持一致

    for (RHIQueueRef slotQueue : QueueSchedule::QueryConfiguredQueues(config))
    {
        RDGQueueFrameSlot slot;
        slot.queue = slotQueue;
        slot.EnsureCommandCount(QUEUE_CHUNK_BUDGET);
        resource.queueSlots.push_back(std::move(slot));
    }
}

void RenderSystem::InitPasses()
{
    meshPasses[MESH_DEPTH_PASS]                 = std::make_shared<DepthPass>();
    meshPasses[MESH_G_BUFFER_PASS]              = std::make_shared<GBufferPass>();
    // MESH_G_BUFFER_THIN_PASS槽（12-08合并刀前置）：GBufferThinPass退役（二桶归GBuffer的新设计另做）——槽位nullptr，枚举保留
    meshPasses[MESH_SKY_PASS]                   = std::make_shared<SkyPass>();                  // 12-09刀2：天空立户（紧跟GBuffer同附件域续画）
    meshPasses[MESH_FORWARD_PASS]               = std::make_shared<ForwardPass>();

    passes[CLUSTER_CULL_PASS]               = std::make_shared<ClusterCullPass>();
    passes[TLAS_UPDATE_PASS]                    = std::make_shared<TLASUpdatePass>();
    passes[EMIT_DRAW_PASS]                    = std::make_shared<EmitDrawPass>();
    passes[CLUSTER_LIGHTING_PASS]               = std::make_shared<ClusterLightingPass>();
    passes[IBL_PASS]                            = std::make_shared<IBLPass>();
    passes[DEPTH_PASS]                          = meshPasses[MESH_DEPTH_PASS];
    // DEPTH_PYRAMID_PASS槽（12-08合并刀）：金字塔并入DepthPass内部子pass——槽位nullptr，枚举保留
    passes[CLIPMAP_PASS]                        = nullptr;
    passes[G_BUFFER_PASS]                       = meshPasses[MESH_G_BUFFER_PASS];
    // G_BUFFER_THIN_PASS槽同上退役（nullptr，枚举保留）
    passes[SKY_PASS]                            = meshPasses[MESH_SKY_PASS];
    passes[REPROJECTION_PASS]                   = std::make_shared<ReprojectionPass>();
    passes[DEFERRED_LIGHTING_PASS]              = std::make_shared<DeferredLightingPass>();     // 0 ?
    passes[RESTIR_DI_PASS]                      = nullptr;
    passes[RESTIR_GI_PASS]                      = nullptr;
    passes[SVGF_PASS]                           = nullptr;
    passes[SSSR_PASS]                           = std::make_shared<SSSRPass>();
    passes[NRD_PASS]                            = nullptr;
    passes[VOLUMETIRC_FOG_PASS]                 = std::make_shared<VolumetricFogPass>();
    passes[FORWARD_PASS]                        = meshPasses[MESH_FORWARD_PASS];
    passes[CLIPMAP_VISUALIZE_PASS]              = nullptr;
    passes[TRANSPARENT_PASS]                    = nullptr;
    passes[PATH_TRACING_PASS]                   = nullptr;
    passes[RAY_TRACING_BASE_PASS]               = nullptr;
    passes[BLOOM_PASS]                          = std::make_shared<BloomPass>();
    passes[FXAA_PASS]                           = std::make_shared<FXAAPass>();
    passes[TAA_PASS]                            = std::make_shared<TAAPass>();
    passes[EXPOSURE_PASS]                       = std::make_shared<ExposurePass>();
    passes[POST_PROCESSING_PASS]                = std::make_shared<PostProcessingPass>();
    passes[GIZMO_PASS]                          = std::make_shared<GizmoPass>();             // 0.4
    passes[TEST_TRIANGLE_PASS]                  = std::make_shared<TestTrianglePass>();
    passes[EDITOR_UI_PASS]                      = std::make_shared<EditorUIPass>();
    passes[PRESENT_PASS]                        = std::make_shared<PresentPass>();
    passes[PRIMITIVE_CULL_PASS]                  = std::make_shared<PrimitiveCullPass>();     // 帧首剔除链刀3：C层（Present后追加=无消费者时序无关，刀4再议位次）

    passes[BLOOM_PASS]->SetEnable(false);       //TODO
    passes[VOLUMETIRC_FOG_PASS]->SetEnable(false);

    // 置空方案作废（用户指出下游依赖会崩）——改占位TLAS方案（TLASUpdatePass单实例
    //   占位，全部主路径trace打简单内容），三个trace pass恢复在场（trace占位TLAS无害）

#if ENABLE_RAY_TRACING
    passes[CLIPMAP_PASS]                    = std::make_shared<ClipmapPass>();
    passes[RESTIR_DI_PASS]                  = std::make_shared<ReSTIRDIPass>();
    passes[RESTIR_GI_PASS]                  = std::make_shared<ReSTIRGIPass>();             // 0.6
    passes[SVGF_PASS]                       = std::make_shared<SVGFPass>();
    passes[NRD_PASS]                        = std::make_shared<NRDPass>();                  // 0.7
    passes[CLIPMAP_VISUALIZE_PASS]          = std::make_shared<ClipmapVisualizePass>();
    passes[PATH_TRACING_PASS]               = std::make_shared<PathTracingPass>();
    passes[RAY_TRACING_BASE_PASS]           = std::make_shared<RayTracingBasePass>();

    passes[CLIPMAP_PASS]->SetEnable(false);
    passes[RESTIR_DI_PASS]->SetEnable(false);
    passes[SVGF_PASS]->SetEnable(false);
    passes[CLIPMAP_VISUALIZE_PASS]->SetEnable(false);
    passes[PATH_TRACING_PASS]->SetEnable(false);
    passes[RAY_TRACING_BASE_PASS]->SetEnable(false);
#endif

    for(auto& pass : passes)
        if(pass) pass->Init();
}

void RenderSystem::Tick()
{

    ENGINE_TIME_SCOPE(RenderSystem::Tick);
    if (EngineContext::World()->GetActiveScene() == nullptr) return;

    {
        ENGINE_TIME_SCOPE(RenderSystem::WaitFence);
        auto& resource = perFrameCommonResources[EngineContext::ThreadPool()->ThreadFrameIndex()];
        resource.fence->Wait();                         // 等待帧栅栏，前一次本帧执行完毕后本帧才可重新开始收集和提交数据
        resource.renderQuery = renderQuery;             // 每帧灌入RDG流水线（Phase 8打点用；nullptr=本帧无查询）

        // 回读上一帧该帧槽的查询结果（fence已过，GPU工作全部完成；query内部按info的enable分派输出）
        if (renderQuery != nullptr)
            renderQuery->ResolveFrame(EngineContext::ThreadPool()->ThreadFrameIndex());
    }

    {
        ENGINE_TIME_SCOPE(RenderSystem::TickManagers);
        // UpdateGlobalSetting();

        // 非常简单的并行
        EngineContext::ThreadPool()->AddQueuedWork([this]() {
            // 准备各个meshpass的绘制信息
            meshManager->Tick();
            });
        EngineContext::ThreadPool()->AddQueuedWork([this]() {
            // Nanite域（2a骨架：registry无每帧工作；页/树喂数自2b/2c起）
            naniteManager->Tick();
            });
        EngineContext::ThreadPool()->AddQueuedWork([this]() {
            // 收集光追instance（TLAS构建在RDG的TLASUpdatePass）
            rayTraceManager->Tick();
            });
        EngineContext::ThreadPool()->AddQueuedWork([this]() {
            // 准备光源信息
            lightManager->Tick();
            });
        EngineContext::ThreadPool()->AddQueuedWork([this]() {
            UpdateGlobalSetting();
            });
        EngineContext::ThreadPool()->WaitIdle();
    }

    BuildRDG(); // RDG的构建目前暂未支持多线程并行，只能串行；执行需要依赖于上面几个manager的数据处理结果

    ExecuteRDG();

    {
        ENGINE_TIME_SCOPE(RenderSystem::SyncRHI);                                   // GPU端瓶颈会导致此处的WaitIdle等待
        EngineContext::ThreadPool()->WaitIdle(ENGINE_THREAD_TYPE_RHI);  // loop里唯一和RHI线程同步的时点，RHI最多会延迟主线程一帧
        EngineContext::ThreadPool()->AddQueuedWork([this]() {
            SubmitRHI();    
            }, ENGINE_THREAD_TYPE_RHI);
    }
}

void RenderSystem::BuildRDG()
{
    auto& resource = perFrameCommonResources[EngineContext::ThreadPool()->ThreadFrameIndex()];
    auto& rdgBuilder = rdgBuilders[EngineContext::ThreadPool()->ThreadFrameIndex()];

    rdgBuilder = std::make_shared<RDGBuilder>();
    {
        ENGINE_TIME_SCOPE(RenderSystem::RDGBuild);

        if(passes[TEST_TRIANGLE_PASS]->IsEnabled()) // Test
        {
            passes[TEST_TRIANGLE_PASS]->Build(*rdgBuilder.get()); 
            passes[EDITOR_UI_PASS]->Build(*rdgBuilder.get()); 
            passes[PRESENT_PASS]->Build(*rdgBuilder.get()); 
        }
        else
        {
            for(auto& pass : passes)
            {
                if(pass)
                {
                    ENGINE_TIME_SCOPE_STR("RDGBuilder::BuildPass::" + pass->GetName());
                    pass->Build(*rdgBuilder.get());
                }
            }

            // 链尾契约校验：必须有pass产出"Final LDR Color"（Gizmo/EditorUI/Present消费它）
            if(rdgBuilder->GetTexture("Final LDR Color").ID() == UINT64_MAX)
                ENGINE_LOG_FATAL("Render pipeline builds no 'Final LDR Color' producer!");
        }
    }

    rdgDependencyGraph = rdgBuilder->GetGraph();
}

void RenderSystem::ExecuteRDG()
{
    ENGINE_TIME_SCOPE(RenderSystem::RDGExecute);

    RDGCompilerRef rdgCompiler = rdgCompilers[EngineContext::ThreadPool()->ThreadFrameIndex()];
    auto& frameResource = perFrameCommonResources[EngineContext::ThreadPool()->ThreadFrameIndex()];

    rdgCompiler->compile_and_execute(rdgDependencyGraph, &frameResource);
}

void RenderSystem::SubmitRHI()
{
    ENGINE_TIME_SCOPE(RenderSystem::SubmitRHI);

    auto& resource = perFrameCommonResources[EngineContext::ThreadPool()->ThreadFrameIndex()];

    // acquire先于全部提交：startSemaphore由graphics首批次wait（Present屏障在graphics流内）
    RHITextureRef swapchainTexture = swapchain->GetNewFrame(nullptr, resource.startSemaphore);

    assert(!resource.queueSlots.empty() && !resource.queueSlots.front().commands.empty());
    resource.queueSlots.front().commands.front()->ExecuteQueueSubmitPlan(resource.submitPlan);

    // Present所在批次已signal finishSemaphore
    swapchain->Present(resource.finishSemaphore);

}

void RenderSystem::UpdateGlobalSetting()
{
    globalSetting.totalTicks = EngineContext::GetCurretTick();
    globalSetting.totalTickTime += EngineContext::GetDeltaTime();
    globalSetting.skyboxMaterialID = EngineContext::World()->GetActiveScene()->GetSkyBox() ?
                                     EngineContext::World()->GetActiveScene()->GetSkyBox()->GetMaterialID() : 0;
    //globalSetting.clusterInspectMode;   // 在Editor里设置
    EngineContext::RenderResource()->SetRenderGlobalSetting(globalSetting);
}
