#pragma once

#include "Function/Render/RHI/RHIStructs.h"
#include "NRD/NRDIntegration.h"
#include "NRDSettings.h"
#include "Function/Render/RenderPass/RenderPass.h"
#include <cstdint>

class NRDPass : public RenderPass
{
public:
    NRDPass() {};
	~NRDPass() {};

	virtual void Init() override final;

	virtual void Build(RDGBuilder& builder) override final;

	virtual std::string GetName() override final { return "NRD"; }

	virtual PassType GetType() override final { return 	NRD_PASS; }

    struct NRDSetting
    {
		uint32_t isBaseColorMetalnessAvailable = 1;
		uint32_t enableAntiFirefly = 1;
		uint32_t demodulate = 1;
		uint32_t denoisedOnly = 0;
		uint32_t specularOnly = 1;
		uint32_t restirEnabled = 0;
		float splitScreen = 0.0f;
		float motionVectorScaleX = 1.0f;
		float motionVectorScaleY = 1.0f;
		float motionVectorScaleZ = 1.0f;
		uint32_t side = 0;          // view_z用：0=双边(legacy), 1=仅specular(q0侧), 2=仅diffuse(q1侧)——NRD双实例拆分
    };

	// 编辑UI直写（12-07降噪/SIGMA段：settings每帧随NRD dispatch下发=改动即时生效）
	NRDSetting& GetSetting()                     { return setting; }
	nrd::RelaxSettings& GetRelaxSettings()       { return relaxSettings; }
	nrd::ReblurSettings& GetReblurSettings()     { return reblurSettings; }
	nrd::SigmaSettings& GetSigmaSettings()       { return sigmaSettings; }

private:
    NRDSetting setting = {};

    // 命名流程刀：GI Merge（nrd_combine升格）专用PC——DI/GI分通道合并，Noisy HDR唯一写入者
    struct GIMergeSetting
    {
        uint32_t addDiffuse = 0;        // GI漫反射通道在绑（0=哑元绑定不读）
        uint32_t addSpecular = 0;
        uint32_t unpackDiffuse = 0;     // 1=NRD(REBLUR)打包解包；0=裸rgba16f（SVGF/无降噪fallback）
        uint32_t unpackSpecular = 0;    // 1=NRD(RELAX)打包解包
        uint32_t demodulate = 0;        // NRD路径沿用setting.demodulate；SVGF路径恒0（输出已乘diffuse）
        uint32_t applySunShadow = 0;    // 1=太阳影链在绑（b-2）；0=哑元不读
    };
    GIMergeSetting mergeSetting = {};

	bool denoisedOnly = false;
	bool debug = false;

	nrd::CommonSettings commonSettings = {};

	nrd::RelaxSettings relaxSettings = {};
	nrd::ReblurSettings reblurSettings = {
		//.planeDistanceSensitivity = 0.35f
	};
    nrd::SigmaSettings sigmaSettings = {};     

    Shader computeShader[3];


	RHIRootSignatureRef copySssrRootSignature;
	RHIRootSignatureRef viewZRootSignature;
	RHIRootSignatureRef combineRootSignature;
    RHIComputePipelineRef computePipeline[3];
	RHITextureRef confidenceTexture;
	RHITextureRef sunShadowTexture;        // 持久刀（11-12）：SIGMA的OUT必须跨帧存活（Copy下帧要读它当history，
	                                       // Sigma.hpp:78实证），RDG池按帧分桶(RDGPool.h:124)会让transient断档
	                                       // ——Init一次创建+每帧Import（布局动态记载制自动接稳态）

	NRDIntegration integrationSpec;
	NRDIntegration integrationDiff;
    NRDIntegration integrationShadow;    
	uint32_t frameIndex = 0;
	EnablePassEditourUI()
};