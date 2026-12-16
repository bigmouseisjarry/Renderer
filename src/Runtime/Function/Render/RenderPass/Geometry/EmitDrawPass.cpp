#include "EmitDrawPass.h"
#include "Core/Util/IndexAlloctor.h"
#include "Function/Global/Definations.h"
#include "Function/Global/EngineContext.h"
#include "Function/Render/RHI/RHIStructs.h"
#include "Function/Render/RenderResource/RenderStructs.h"
#include "Function/Render/RenderPass/Geometry/PrimitiveCullPass.h"
#include "Function/Render/RenderPass/MeshPass.h"
#include "Function/Render/RenderPass/RenderPass.h"

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

void EmitDrawPass::Init()
{
    auto backend = EngineContext::RHI();

    cullingShader               = Shader(EngineContext::File()->ShaderPath() + "Geometry/emit_draw.comp.spv", SHADER_FREQUENCY_COMPUTE);

    RHIRootSignatureInfo rootSignatureInfo = {};
    rootSignatureInfo.AddEntry(EngineContext::RenderResource()->GetPerFrameRootSignature()->GetInfo())
                     .AddEntry(EngineContext::RenderResource()->GetBindlessRootSignature()->GetInfo())
                     .AddEntry(EngineContext::RenderResource()->GetSet2RootSignature()->GetInfo())
                     .AddPushConstant({ sizeof(EmitDrawSetting), SHADER_FREQUENCY_COMPUTE });

    rootSignature = backend->CreateRootSignature(rootSignatureInfo);

    RHIComputePipelineInfo pipelineInfo     = {};
    pipelineInfo.rootSignature              = rootSignature;

    pipelineInfo.computeShader              = cullingShader.shader;
    cullingPipeline                         = backend->CreateComputePipeline(pipelineInfo);
}

void EmitDrawPass::Build(RDGBuilder& builder)
{
    auto& passes = EngineContext::Render()->GetMeshPasses();

    // C层产出（枚举序PRIMITIVE_CULL_PASS=0先Build=节点已在；读边声明=跨pass序C→合成）
    RDGBufferHandle cullTickets = builder.GetBuffer("Cull Tickets");
    RDGBufferHandle cullMeta = builder.GetBuffer("Cull Meta");

    // 两表（RRM持久账本；合成只读）
    RDGBufferHandle verdictTable = builder.GetOrCreateBuffer("Bin Verdict Table")
        .Import(EngineContext::RenderResource()->GetVerdictTableBuffer(), RESOURCE_STATE_SHADER_RESOURCE)
        .Finish();
    RDGBufferHandle recipeTable = builder.GetOrCreateBuffer("Bin Recipe Table")
        .Import(EngineContext::RenderResource()->GetRecipeTableBuffer(), RESOURCE_STATE_SHADER_RESOURCE)
        .Finish();

    // 合成派发上界=C层primitiveInstanceCount（CPU对账基线≥GPU ticketCount，shader越界静默）
    uint32_t primitiveInstanceCount = 0;
    auto primitiveCullPass = std::dynamic_pointer_cast<PrimitiveCullPass>(EngineContext::Render()->GetPasses()[PRIMITIVE_CULL_PASS]);
    if(primitiveCullPass) primitiveInstanceCount = primitiveCullPass->GetPrimitiveInstanceCount(EngineContext::ThreadPool()->ThreadFrameIndex());

    // 遍历每一个标记为 Mesh_Pass 的 pass
    for(uint32_t i = 0; i < MESH_PASS_TYPE_MAX_CNT; i++)
    {
        if(!passes[i]) continue;

        std::string indexStrX = " [" + std::to_string(i) + "]";

        auto pass0Builder = builder.CreateComputePass(GetName() + " Mesh" + indexStrX)
            .RootSignature(rootSignature)
            .Shaders({cullingShader.shader});            // S5-E：边时校验要求Shaders先于边（声明在循环外、边之前）

        auto& passDgcBuffers = passes[i]->GetMeshPassProcessor()->GetDgcBuffers();

        RDGBufferHandle meshMeta = builder.CreateBuffer("Mesh Dgc Meta" + indexStrX)   // ★12-15词表刀：旧"Mesh Cull Setting"随Setting/Cull残根退役（消费侧四pass GetBuffer同刀迁）
            .Import(passDgcBuffers->meshMetaBuffer.buffer, RESOURCE_STATE_UNORDERED_ACCESS)
            .Finish();

        RDGBufferHandle meshDrawCommands = builder.CreateBuffer("Mesh Draw Commands" + indexStrX)
            .Import(passDgcBuffers->meshStreamBuffer.buffer, RESOURCE_STATE_INDIRECT_ARGUMENT)
            .Finish();

        pass0Builder
            .Read(2, SET2_BINDING_BIN_VERDICT_TABLE, 0, verdictTable)
            .Read(2, SET2_BINDING_BIN_RECIPE_TABLE, 0, recipeTable)
            .Read(2, SET2_BINDING_CULL_TICKETS, 0, cullTickets)
            .ReadWrite(2, SET2_BINDING_CULL_META, 0, cullMeta)
            .ReadWrite(2, SET2_BINDING_MESH_DGC_META, 0, meshMeta)
            .ReadWrite(2, SET2_BINDING_MESH_DGC_DRAW_COMMANDS, 0, meshDrawCommands)
			.PassIndex(i, primitiveInstanceCount)            // pass类型、合成派发上界（C层对账基线）
            .Execute([&](RDGPassContext context) {

                EmitDrawSetting setting = emitSetting;
                setting.binCol = BinColOfMeshPass(context.passIndex[0]);    // 表1列=两本账映射
                setting.viewId = 0;                                         // ★期2：消费主视图票据窗（期3=viewGroup(i)真值）
                setting.ticketBase = ViewTicketBase(0);                     // 主视图窗基址=0（ViewDataRow.ticketBase同源）

                RHICommandListRef command = context.command;
                command->SetComputePipeline(cullingPipeline);
                command->BindDescriptorSet(EngineContext::RenderResource()->GetPerFrameDescriptorSet(), 0);
                command->BindDescriptorSet(EngineContext::RenderResource()->GetPoolDescriptorSet(), 1);
                command->BindDescriptorSet(context.descriptors[2], 2);
                command->PushConstants(&setting, sizeof(EmitDrawSetting), SHADER_FREQUENCY_COMPUTE);
                if(context.passIndex[1] > 0)                    // 零票据=零派发（Dispatch(0)非法）
                    command->Dispatch(  (context.passIndex[1] + 63) / 64,       // 线程-票据公式（线程守卫ticketCount）
                                        1,
                                        1);
            })
            .Finish();
    }
}

void EmitDrawPass::CollectStatisticDatas()
{
    auto& passes = EngineContext::Render()->GetMeshPasses();

    for(uint32_t i = 0; i < MESH_PASS_TYPE_MAX_CNT; i++)
    {
        readBackDatas[i].clear();
        if(!passes[i]) continue;
        auto& buffers = passes[i]->GetMeshPassProcessor()->GetDgcBuffers();
        MeshDgcMeta meshMeta = {};             // ★12-15 j维退役：单例直读（原逐j循环消亡）
        buffers->meshMetaBuffer.GetData(&meshMeta, sizeof(MeshDgcMeta), 0);
        readBackDatas[i].push_back(meshMeta);
    }
}
