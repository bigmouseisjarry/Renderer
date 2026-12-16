#pragma once

#include "Function/Render/RenderPass/RenderPass.h"
#include <cstdint>

class DeferredLightingPass : public RenderPass
{
public:
    DeferredLightingPass() = default;
    ~DeferredLightingPass() {};

    virtual void Init() override final;

    virtual void Build(RDGBuilder& builder) override final;

    virtual std::string GetName() override final { return "Deferred Lighting"; }

    virtual PassType GetType() override final { return DEFERRED_LIGHTING_PASS; }

private:
	struct DeferredLightingSetting{
		uint32_t mode = 0;
	};
	DeferredLightingSetting setting = {};

    Shader localShader;           
    Shader directionalShader;     
    Shader sunShader;             
    Shader compositeShader;       

    RHIRootSignatureRef rootSignature;

    RHIComputePipelineRef localPipeline;
    RHIComputePipelineRef directionalPipeline;
    RHIComputePipelineRef sunPipeline;
    RHIComputePipelineRef compositePipeline;

private:
    EnablePassEditourUI()
};
