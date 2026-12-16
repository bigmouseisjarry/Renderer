#pragma once

#include "Core/Math/Math.h"
#include "Function/Global/Definations.h"
#include "Function/Render/RenderResource/Buffer.h"
#include "Function/Render/RenderResource/RenderStructs.h"

#include "Function/Render/RenderResource/Shader.h"
#include "Function/Render/RenderPass/RenderPass.h"
#include <array>
#include <cstdint>
#include <vector>

// 帧首剔除链刀3：C层（GPU compute视锥+上帧HZB遮挡→紧凑票据{B行号,A行号}）。
// 输入=A/B行(set1)+相机(set0)+上帧HiZ(set2跨帧"Depth Max"，EmitDrawPass同款lagged单遍)
//   +CPU每帧烙的参测primitive派发表（★12-14组件自报直连：Drawable::CollectPrimitiveCullEntry与
//   CollectDrawBatch同遍历双产出；sky域forceVisible旗标）；
// 产出=tickets(b136)+meta.ticketCount(b137)。消费者=刀4传统合成/刀5走树（本刀为纯产出验证）。
// 枚举位次=Present后追加（刀3无消费者=时序无关）；刀4演化EmitDrawPass吃票据时再议位次前移。
// UE对照=SceneCulling的FSceneInstanceCullingQuery产出（实例级视锥+遮挡，ours v1=球测+HiZ球测）
class PrimitiveCullPass : public RenderPass
{
public:
	PrimitiveCullPass() = default;
	~PrimitiveCullPass() {};

	virtual void Init() override final;

	virtual void Build(RDGBuilder& builder) override final;

	virtual std::string GetName() override final { return "Primitive Cull"; }

	virtual PassType GetType() override final { return PRIMITIVE_CULL_PASS; }

	// RMM::PrepareMeshPass调用（Tick线程=Build同线程同帧槽）：参测primitive派发表落盘+meta清零烙count
	// （count=0合法=空场景零工作组；ticketCount清零=GPU原子域每帧重播种，clusterMetaBuffer同款）
	void SetPrimitiveCullList(const PrimitiveCullEntry* entries, uint32_t count, uint32_t primitiveInstanceCount);

	// 刀4：合成CS派发上界（CPU对账基线≥GPU ticketCount——线程越界静默退出；EmitDrawPass::Build查询）
	uint32_t GetPrimitiveInstanceCount(uint32_t slot) const { return primitiveInstanceCount[slot]; }

	// ★刀5：票据/meta本体读口（ClusterCullPass Build先于本pass枚举序——消费侧GetOrCreateBuffer
	// +Import双声明收敛=RDG同节点惯例，GBuffer/DrawInfos同款；边序=写者(本pass)→读者(traversal)）
	RHIBufferRef GetTicketBuffer(uint32_t slot) { return ticketBuffers[slot].buffer; }
	RHIBufferRef GetMetaBuffer(uint32_t slot)  { return metaBuffers[slot].buffer; }

	// 上一帧票据数回读+节流日志（对照画面可见实例数=刀3验收判据；时序=PrepareMeshPass头部每帧调用，
	// 本帧清零前读=上帧终值——RenderMeshManager调用点）
	void CollectStatisticDatas();

	// ★12-14 UI回读快照读口（PassWidget哑显示）：权限=不开buffer洞，公开的是每帧烙入的24B POD快照——
	// UI不懂slot/不懂时序/不碰metaBuffers，数据所有权留在pass内
	const PrimitiveCullMeta& GetStats() const { return stats; }

private:
	struct PrimitiveCullSetting
	{
		uint32_t primitiveCount = 0;        // 工作组数=参测primitive数
		uint32_t viewId = 0;                // ★期2多视图：本段视图下标（注册表行+票据窗+per-view计数器寻址）
		uint32_t disableOcclusionCulling = 0;
		uint32_t disableFrustrumCulling = 0;
	};
	PrimitiveCullSetting setting = {};

	Shader cullShader;

	RHIRootSignatureRef rootSignature;
	RHIComputePipelineRef cullPipeline;

	// buffer族=vector空起步+Init期emplace_back：创建时序留在Init()与boot序解耦（★约定=RHI对象创建
	// 一律在Init()，pass构造今在InitPasses()=RHIBackend::Init之后，时机不依赖该事实）；Buffer<T>=
	// 单结构体语义（每槽一个struct）；槽位=FRAMES_IN_FLIGHT固定（创建点唯一被for圈死，vector可增长性
	// 在此是死的——array<Buffer>须声明期建、array<DynamicBuffer>滥用动态容量语义，权衡后vector最贴合）
	std::vector<Buffer<PrimitiveCullMeta>> metaBuffers;                 // CPU烙count清票数+GPU原子累加
	std::vector<Buffer<CullTicketStream>> ticketBuffers;                // GPU-only票据流（容量=B账本容量）
	PrimitiveCullMeta stats = {};                                       // UI回读快照（CollectStatisticDatas每帧烙入，printf的300帧节流不约束它）
	std::array<DynamicBuffer<PrimitiveCullEntry>, FRAMES_IN_FLIGHT> listBuffers;   // stub先行（256起步Reserve自愈）
	std::array<uint32_t, FRAMES_IN_FLIGHT> dispatchCounts = {};
	std::array<uint32_t, FRAMES_IN_FLIGHT> primitiveInstanceCount = {};     // 刀4：合成派发上界（CPU侧副本）

	uint64_t frameCounter = 0;

	EnablePassEditourUI()
};
