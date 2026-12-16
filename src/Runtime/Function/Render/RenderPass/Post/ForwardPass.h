#pragma once

#include "Function/Render/RenderPass/MeshPass.h"
#include "Function/Render/RenderPass/RenderPass.h"

class ForwardPass : public MeshPass
{
public:
    ForwardPass() {};
	~ForwardPass() {};

	virtual void Init() override final;

	virtual void Build(RDGBuilder& builder) override final;

	virtual std::string GetName() override final { return "Forward"; }

    virtual PassType GetType() override final { return FORWARD_PASS; }

private:
    Shader vertexShader;
    Shader clusterVertexShader;
    Shader fragmentShader;

    RHIRootSignatureRef rootSignature;

    friend class ForwardPassProcessor;

private:
	EnablePassEditourUI()
};

class ForwardPassProcessor : public MeshPassProcessor
{
public:
    ForwardPassProcessor(ForwardPass* pass) { this->pass = pass; }

    virtual void OnFillRecipe() override final;   // ★12-13：表2填写壳（栏号字面声明于cpp重载处）

    virtual void OnCollectBatch(const MeshBatch& batch) override final;     // 前向透明=translucent桶（政策自持）
    // OnBuildDrawInfo重载退役——★刀5：展开机器整体消亡（名单发射机器=最后读者）
    virtual RHIGraphicsPipelineRef OnCreatePipeline(const DrawPipelineState& pipelineState) override final;

private:
    ForwardPass* pass;
};