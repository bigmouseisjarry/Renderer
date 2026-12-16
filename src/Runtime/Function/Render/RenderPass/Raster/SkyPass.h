#pragma once

#include "Function/Render/RHI/RHIStructs.h"
#include "Function/Render/RenderPass/MeshPass.h"
#include "Function/Render/RenderPass/RenderPass.h"
#include <cstdint>

// 天空立户（12-09刀2）：bSky材质专属pass，紧跟G-Buffer=同附件域续画（emission直通光照路径保持不变，
//   附件/纹理流程转正=后续重建项）。收集判据=bSky支线位（Depth/GBuffer排天）；色附件全LOAD/S（续写非覆盖），
//   深度LEQ测+写（skybox顶点推z=w最远=16处>0.99999f阈值契约值）。
//   剔除：SKY不入emit_draw.comp屏空分支=恒可见（200³盒随相机，剔除无意义）。
class SkyPass : public MeshPass
{
public:
    SkyPass() {};
	~SkyPass() {};

	virtual void Init() override final;

	virtual void Build(RDGBuilder& builder) override final;

	virtual std::string GetName() override final { return "Sky"; }

    virtual PassType GetType() override final { return SKY_PASS; }

private:
    Shader vertexShader;
    Shader fragmentShader;

    RHIRootSignatureRef rootSignature;

    friend class SkyPassProcessor;

private:
	EnablePassEditourUI()
};

class SkyPassProcessor : public MeshPassProcessor
{
public:
    SkyPassProcessor(SkyPass* pass) { this->pass = pass; }

    virtual void OnFillRecipe() override final;   // ★12-13：表2填写壳（栏号字面声明于cpp重载处）

    virtual void OnCollectBatch(const MeshBatch& batch) override final;     // 天空专属=bSky位（政策自持）
    // OnBuildDrawInfo重载退役——★刀4/5：展开机器槽位消亡
    virtual RHIGraphicsPipelineRef OnCreatePipeline(const DrawPipelineState& pipelineState) override final;

private:
    SkyPass* pass;
};
