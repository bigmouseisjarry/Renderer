#pragma once

#include "Function/Render/RHI/RHIStructs.h"
#include "Function/Render/RenderPass/RenderPass.h"
#include "Function/Render/RenderPass/MeshPass.h"

class DepthPass : public MeshPass
{
public:
    DepthPass() {};
	~DepthPass() {};

	virtual void Init() override final;

	virtual void Build(RDGBuilder& builder) override final;

	virtual std::string GetName() override final { return "Depth"; }

    virtual PassType GetType() override final { return DEPTH_PASS; }

private:
    Shader vertexShader;
    Shader clusterVertexShader;
    Shader fragmentShader;

    RHIRootSignatureRef rootSignature;

    // 深度金字塔（12-08合并刀：原DepthPyramidPass并入本pass——同pass内两阶段：深度render写完→pyramid compute读）
    struct DepthPyramidSetting
    {
        uint32_t mode = 0;
        uint32_t mipLevel = 0;
    };

    Shader pyramidComputeShader;
    RHIRootSignatureRef pyramidRootSignature;
    RHIComputePipelineRef pyramidPipeline;

    void BuildPyramid(RDGBuilder& builder, uint32_t mode, RDGTextureHandle depthMip);

    friend class DepthPassProcessor;

private:
	EnablePassEditourUI()
};

class DepthPassProcessor : public MeshPassProcessor
{
public:
    DepthPassProcessor(DepthPass* pass) { this->pass = pass; }

    virtual void OnFillRecipe() override final;   // ★12-13：表2填写壳（栏号字面声明于cpp重载处）

    virtual void OnCollectBatch(const MeshBatch& batch) override final;     // Z prepass=不透明+masked（政策自持）
    // OnBuildDrawInfo重载退役——★刀5：展开机器整体消亡（名单发射机器=最后读者）
    virtual RHIGraphicsPipelineRef OnCreatePipeline(const DrawPipelineState& pipelineState) override final;

private:
    DepthPass* pass;
};