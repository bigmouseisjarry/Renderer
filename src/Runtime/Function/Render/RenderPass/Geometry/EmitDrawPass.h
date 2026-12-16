#pragma once

#include "Core/Math/Math.h"
#include "Function/Global/Definations.h"
#include "Function/Render/RenderResource/Buffer.h"
#include "Function/Render/RenderResource/RenderStructs.h"

#include "Function/Render/RenderResource/Shader.h"
#include "Function/Render/RenderPass/MeshPass.h"
#include "Function/Render/RenderPass/RenderPass.h"
#include <array>
#include <cstdint>
#include <vector>

class EmitDrawPass : public RenderPass
{
public:
	EmitDrawPass() = default;
	~EmitDrawPass() {};

	virtual void Init() override final;

	virtual void Build(RDGBuilder& builder) override final;

	virtual std::string GetName() override final { return "Emit Draw"; }

	virtual PassType GetType() override final { return EMIT_DRAW_PASS; }

	const std::array<std::vector<MeshDgcMeta>, MESH_PASS_TYPE_MAX_CNT>& GetReadBackDatas() const { return readBackDatas; }

	void CollectStatisticDatas();

private:
	// 票据窗（viewId+ticketBase——本pass消费的C层视图段；期3阴影视图接viewGroup真值）
	struct EmitDrawSetting
	{
		uint32_t binCol = 0;	// 表1列号（BinColOfMeshPass两本账映射）
		uint32_t viewId = 0;	// C层视图段（现=0主视图）
		uint32_t ticketBase = 0;	// 票据窗基址（ViewTicketBase(0)=0）
	};
	EmitDrawSetting emitSetting = {};

    Shader cullingShader;

    RHIRootSignatureRef rootSignature;
    RHIComputePipelineRef cullingPipeline;

private:
	std::array<std::vector<MeshDgcMeta>, MESH_PASS_TYPE_MAX_CNT> readBackDatas;	// 每帧回读（PrepareMeshPass头部调用）

	EnablePassEditourUI()
};