#pragma once

#include "Function/Render/RenderPass/RenderPass.h"

class PresentPass : public RenderPass
{
public:
    PresentPass() {};
	~PresentPass() {};

	virtual void Init() override final;

	virtual void Build(RDGBuilder& builder) override final;

	virtual std::string GetName() override final { return "Present"; }

	virtual PassType GetType() override final { return PRESENT_PASS; }

private:
	// 12-07透光实验刀：encode收口compute（Final LDR线性域→精确sRGB→UNORM8中转纹理）
    Shader computeShader;
    RHIRootSignatureRef rootSignature;
    RHIComputePipelineRef computePipeline;

	EnablePassEditourUI()
};