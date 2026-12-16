#pragma once

#include "Function/Render/RenderPass/RenderPass.h"
#include "Function/Render/RenderResource/Buffer.h"

#include <array>

// v2Nanite树遍历pass（新域——RenderNaniteManager的第一个每帧GPU工作件）。
// 读manager全局三件套+实例表，写旧契约（MESH_CLUSTER_DRAW_INFOS/CLUSTER_DRAW_COMMANDS）——
// 光栅pass结构零改动。2d-5多槽（元素分址+LUT域偏移）：depth+gbuffer两槽（j=0主相机）。
class ClusterCullPass : public RenderPass
{
public:
    void Init() override final;
    void Build(RDGBuilder& builder) override final;

    virtual PassType GetType() override final { return CLUSTER_CULL_PASS; }
    virtual std::string GetName() override final { return "Cluster Cull"; }

private:
    Shader cullShader;
    RHIRootSignatureRef rootSignature;
    RHIComputePipelineRef cullPipeline;
};
