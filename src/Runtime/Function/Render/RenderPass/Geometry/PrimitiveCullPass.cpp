#include "PrimitiveCullPass.h"
#include "Function/Global/EngineContext.h"
#include "Function/Render/RHI/RHIStructs.h"
#include "Function/Render/RenderPass/RenderPass.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

void PrimitiveCullPass::Init()
{
    auto backend = EngineContext::RHI();

    cullShader                  = Shader(EngineContext::File()->ShaderPath() + "Geometry/instance_cull.comp.spv", SHADER_FREQUENCY_COMPUTE);

    RHIRootSignatureInfo rootSignatureInfo = {};
    rootSignatureInfo.AddEntry(EngineContext::RenderResource()->GetPerFrameRootSignature()->GetInfo())
                     .AddEntry(EngineContext::RenderResource()->GetBindlessRootSignature()->GetInfo())
                     .AddEntry(EngineContext::RenderResource()->GetSet2RootSignature()->GetInfo())
                                                                                                                                                                                             .AddPushConstant({sizeof(PrimitiveCullSetting), SHADER_FREQUENCY_COMPUTE});

    rootSignature = backend->CreateRootSignature(rootSignatureInfo);

    RHIComputePipelineInfo pipelineInfo     = {};
    pipelineInfo.rootSignature              = rootSignature;

    pipelineInfo.computeShader              = cullShader.shader;
    cullPipeline                            = backend->CreateComputePipeline(pipelineInfo);

    for(uint32_t i = 0; i < FRAMES_IN_FLIGHT; i++)
    {
        metaBuffers.emplace_back(RESOURCE_TYPE_RW_BUFFER);
        ticketBuffers.emplace_back(RESOURCE_TYPE_RW_BUFFER, MEMORY_USAGE_GPU_ONLY);
        listBuffers[i].Init(RESOURCE_TYPE_RW_BUFFER, 256);      // stub先行纪律：起步256条目，Reserve自愈扩
    }
}

void PrimitiveCullPass::Build(RDGBuilder& builder)
{
    // 局部按值捕获（RDG Execute lambda纪律：成员用&、Build局部用拷贝——悬空前科）
    uint32_t slot           = EngineContext::ThreadPool()->ThreadFrameIndex();
    uint32_t primitiveCount = dispatchCounts[slot];
    uint32_t viewCount      = EngineContext::RenderResource()->GetViewCount(slot);   // ★期2：本帧注册视图数（现=1主视图）

    RDGTextureHandle depthMax = builder.GetOrCreateTexture("Depth Max")
        .Import(EngineContext::RenderResource()->GetDepthPyramidTexture(1))
        .Finish();

    RDGBufferHandle dispatchList = builder.CreateBuffer("Primitive Cull List")
        .Import(listBuffers[slot].GetBuffer(), RESOURCE_STATE_SHADER_RESOURCE)
        .Finish();

    RDGBufferHandle viewRegistry = builder.GetOrCreateBuffer("View Registry")
        .Import(EngineContext::RenderResource()->GetViewRegistryBuffer(slot), RESOURCE_STATE_SHADER_RESOURCE)
        .Finish();

    RDGBufferHandle tickets = builder.GetOrCreateBuffer("Cull Tickets")
        .Import(ticketBuffers[slot].buffer, RESOURCE_STATE_UNORDERED_ACCESS)
        .Finish();

    RDGBufferHandle meta = builder.GetOrCreateBuffer("Cull Meta")
        .Import(metaBuffers[slot].buffer, RESOURCE_STATE_UNORDERED_ACCESS)
        .Finish();

    builder.CreateComputePass(GetName())
        .RootSignature(rootSignature)
        .Shaders({cullShader.shader})                // 边时校验：Shaders先于边
        .Read(2, SET2_BINDING_HISTORY_DEPTH_PYRAMID, 1, depthMax, VIEW_TYPE_2D, {})
        .Read(2, SET2_BINDING_PRIMITIVE_CULL_LIST, 0, dispatchList)
        .Read(2, SET2_BINDING_VIEW_REGISTRY, 0, viewRegistry)
        .ReadWrite(2, SET2_BINDING_CULL_TICKETS, 0, tickets)
        .ReadWrite(2, SET2_BINDING_CULL_META, 0, meta)
        .Execute([&, slot, primitiveCount, viewCount](RDGPassContext context) {

            RHICommandListRef command = context.command;
            command->SetComputePipeline(cullPipeline);
            command->BindDescriptorSet(EngineContext::RenderResource()->GetPerFrameDescriptorSet(), 0);
            command->BindDescriptorSet(EngineContext::RenderResource()->GetPoolDescriptorSet(), 1);
            command->BindDescriptorSet(context.descriptors[2], 2);
            for(uint32_t v = 0; v < viewCount; v++)     // per-view dispatch段（同一派发表逐视图重测；视图去重=C按视图跑一次全pass类型共享
            {                                          
                PrimitiveCullSetting pushSetting = setting;
                pushSetting.primitiveCount = primitiveCount;
                pushSetting.viewId = v;

                command->PushConstants(&pushSetting, sizeof(PrimitiveCullSetting), SHADER_FREQUENCY_COMPUTE);
                if(primitiveCount > 0)                  // 零参测=零派发（Dispatch(0)非法）
                    command->Dispatch(  primitiveCount,                 // 一工作组=一参测primitive（组内64线程跨步遍历
                                        1,                              //   该primitive实例区间——primitive数=工作组数，
                                        1);                             //   不可用(count+63)/64的线程-物体公式）
            }
        })
        .Finish();
}

void PrimitiveCullPass::SetPrimitiveCullList(const PrimitiveCullEntry* entries, uint32_t count, uint32_t primitiveInstanceCountIn)
{
    uint32_t slot = EngineContext::ThreadPool()->ThreadFrameIndex();
    if(count > 0)
    {
        listBuffers[slot].Reserve(count);
        listBuffers[slot].SetData(entries, count);
    }
    dispatchCounts[slot] = count;
    primitiveInstanceCount[slot] = primitiveInstanceCountIn;    // 合成派发上界CPU副本（改名后不再遮蔽成员）

    PrimitiveCullMeta meta = {};
    meta.primitiveCount = count;
    meta.primitiveInstanceCount = primitiveInstanceCountIn;
    metaBuffers[slot].SetData(meta);                // ticketCount清零（GPU原子域每帧重播种）
}

void PrimitiveCullPass::CollectStatisticDatas()
{
    frameCounter++;

    uint32_t slot = EngineContext::ThreadPool()->ThreadFrameIndex();
    metaBuffers[slot].GetData(&stats);              // 每帧烙UI快照（本帧清零前=上帧终值；持久映射memcpy零成本）
    if(frameCounter % 300 != 0) return;             // printf节流（快照不节流=UI每帧新鲜）

    printf("[PrimitiveCull] frame %llu(slot%u): primitives %u, primInstances %u, tickets[0] %u (rt[1] %u), frustumFail[0] %u, occlusionFail[0] %u\n",
           (unsigned long long)frameCounter, slot, stats.primitiveCount, stats.primitiveInstanceCount, stats.ticketCount[0],
           stats.ticketCount[RT_CULL_VIEW_ID], stats.frustumFail[0], stats.occlusionFail[0]);
}
