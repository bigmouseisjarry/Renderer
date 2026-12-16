#pragma once

#include "Function/Render/RenderPass/RenderPass.h"
#include <cstdint>

class PostProcessingPass : public RenderPass
{
public:
    PostProcessingPass() {};
	~PostProcessingPass() {};

	virtual void Init() override final;

	virtual void Build(RDGBuilder& builder) override final;

	virtual std::string GetName() override final { return "Post Processing"; }

	virtual PassType GetType() override final { return POST_PROCESSING_PASS; }

	struct PostProcessingSetting
	{
		int enable = 1;
		float exposure = 0.4f;
		float luminance = 0.1f;
		float saturation = 1.0f;
		float contrast = 1.0f;
		uint32_t mode = 2;
		uint32_t fixLuminance = 0;
	};

	// 编辑UI直写（12-07 CAMERA段：每帧push常量=下帧生效）
	PostProcessingSetting& GetSetting()             { return setting; }

private:
	PostProcessingSetting setting;

    Shader computeShader;

    RHIRootSignatureRef rootSignature;
    RHIComputePipelineRef computePipeline;

	EnablePassEditourUI()
};