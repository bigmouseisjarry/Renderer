#include "PassWidget.h"
#include "Function/Global/EngineContext.h"
#include "Function/Render/RenderPass/Geometry/PrimitiveCullPass.h"
#include "Function/Render/RenderPass/Geometry/EmitDrawPass.h"

#include <imgui.h>

// per-mesh-pass execCount求和（无lambda纯静态自由函数约定）：readBackDatas每间接缓冲一条meta，
// UI摘要取Σ=该pass通过判决表发射的总行数
static uint32_t SumExecCount(const std::vector<MeshDgcMeta>& metas)
{
	uint32_t sum = 0;
	for (const auto& meta : metas)
		sum += meta.execCount;
	return sum;
}

namespace PassWidget
{
	// TAA()：画完不换行（SameLine状态留给调用方——RenderPanelWidget的TAA+Resolution scale同行布局依赖此约定）
	// 效果开关→TAAPass启停；全参数面板（jitter模式/历史钳制/锐化等）=将来新写具名函数，不分支
	void TAA()
	{
		bool taa = EngineContext::Render()->IsPassEnabled(TAA_PASS);
		if (ImGui::Checkbox("TAA", &taa))
			EngineContext::Render()->SetPassEnabled(TAA_PASS, taa);
	}

	// PrimitiveCull()：剔除链回读（PrimitiveCullPass::GetStats哑显示——数据所有权在pass，UI不懂slot/时序）
	// 摘要行形态（★12-14用户选型，备选的折叠表格/对齐列表已否）：一行双色=名字暗灰/数值白，
	// fail合计非0整行转橙警（剔除链出问题自己跳出来）；细节明细=控制台[PrimitiveCull] printf
	void PrimitiveCull()
	{
		auto pass = std::dynamic_pointer_cast<PrimitiveCullPass>(EngineContext::Render()->GetPasses()[PRIMITIVE_CULL_PASS]);
		if (!pass) return;
		const PrimitiveCullMeta& meta = pass->GetStats();

		ImGui::TextDisabled("Primitive Cull");
		ImGui::SameLine();
		uint32_t failTotal = meta.frustumFail[0] + meta.occlusionFail[0];   // ★期2：视图0=主视图（per-view计数器数组；期3多视图时按视图行展开）
		if (failTotal != 0)
			ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.2f, 1.0f), "%u prim / %u inst / %u tick / fail %u+%u",
				meta.primitiveCount, meta.primitiveInstanceCount, meta.ticketCount[0], meta.frustumFail[0], meta.occlusionFail[0]);
		else
			ImGui::Text("%u prim / %u inst / %u tick / fail 0", meta.primitiveCount, meta.primitiveInstanceCount, meta.ticketCount[0]);
	}

	// EmitDraw()：剔除成果摘要（EmitDrawPass::GetReadBackDatas哑显示）——每mesh pass的ΣexecCount
	// =该pass通过判决表发射的总行数；四启用槽[0,1,2,5]，transparent/thin无列不参测
	void EmitDraw()
	{
		auto pass = std::dynamic_pointer_cast<EmitDrawPass>(EngineContext::Render()->GetPasses()[EMIT_DRAW_PASS]);
		if (!pass) return;
		const auto& readBack = pass->GetReadBackDatas();

		ImGui::TextDisabled("Emit Draw");
		ImGui::SameLine();
		ImGui::Text("depth %u, gbuffer %u, forward %u, sky %u",
			SumExecCount(readBack[MESH_DEPTH_PASS]),
			SumExecCount(readBack[MESH_G_BUFFER_PASS]),
			SumExecCount(readBack[MESH_FORWARD_PASS]),
			SumExecCount(readBack[MESH_SKY_PASS]));
	}
}
