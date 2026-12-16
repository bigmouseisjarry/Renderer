#pragma once

#include "Function/Render/RHI/RHIStructs.h"
#include "Function/Render/RenderResource/Shader.h"
#include "Function/Render/RenderResource/Buffer.h"
#include "Function/Render/RenderPass/MeshPass.h"
#include "Function/Render/RenderPass/RenderPass.h"
#include <cstdint>
#include <array>

class GBufferPass : public MeshPass
{
public:
    GBufferPass() {};
	~GBufferPass() {};

	virtual void Init() override final;

	virtual void Build(RDGBuilder& builder) override final;

	virtual std::string GetName() override final { return "G-Buffer"; }

    virtual PassType GetType() override final { return G_BUFFER_PASS; }

private:
    Shader vertexShader;
    Shader clusterVertexShader;         // UE对齐刀：簇段=default_cluster.vert真三角硬件光栅（varying布局与default.vert逐位同构）
    Shader fragmentShader;
    RHIBufferRef settingBuffer;

    RHIRootSignatureRef rootSignature;

    friend class GBufferPassProcessor;

private:
	EnablePassEditourUI()
};

class GBufferPassProcessor : public MeshPassProcessor
{
public:
    GBufferPassProcessor(GBufferPass* pass) { this->pass = pass; }

    virtual void OnFillRecipe() override final;   // ★12-13：表2填写壳（栏号字面声明于cpp重载处）

    virtual void OnCollectBatch(const MeshBatch& batch) override final;     // 延迟主箱=不透明（政策自持）
    virtual RHIGraphicsPipelineRef OnCreatePipeline(const DrawPipelineState& pipelineState) override final;
    // OnBuildDrawInfo/OnBuildDrawCommands重载退役——★刀5：展开机器整体消亡（名单发射机器=最后读者）

private:
    GBufferPass* pass;
};