#pragma once

#include "Function/Global/Definations.h"
#include "Function/Render/RenderResource/Shader.h"
#include "Function/Render/RenderResource/Sampler.h"
#include "Function/Render/RenderResource/Buffer.h"
#include "Function/Render/RenderResource/Material.h"
#include "Function/Render/RHI/RHIStructs.h"
#include "Function/Render/RDG/RDGBuilder.h"

#include <string>
#include <cstdint>

enum PassType
{
    PRIMITIVE_CULL_PASS,         // 帧首剔除链刀4：C层（GPU compute逐实例视锥+上帧HiZ→紧凑票据{B行号,A行号}）。
                                // ★刀5复位枚举0（12-12）：traversal同帧消费票据——RDG公理"添加序=执行序"
                                //   压过跨创建序读边（GPU门计数探针实证：traversal枚举在C前=烙#00先执行，
                                //   读CPU播种的ticketCount=0→守卫全退256=nanite全隐案真因）。
                                //   刀4位0实验的"隔帧全黑"真因后来实锤=RegisterPipeline早退案（位次被冤枉）；
                                //   12-05刀b注：traversal<TLAS的薄顶盖Build序约束已随喂数移交消亡。
                                //   跨帧HiZ读=lagged种子机制（DepthMax上帧值），同帧零依赖=位0安全
    CLUSTER_CULL_PASS,      // 2d树遍历（吃C层票据；先于EMIT_DRAW_PASS——覆盖槽的旧cluster剔除被门控）。
                                // 必须在TLAS_UPDATE_PASS之前Build（枚举序纪律：TLAS晚于traversal）；
                                // 薄顶盖refs/infos喂数已随12-05刀b移交TLASUpdatePass（原首注时序约束消亡）
    TLAS_UPDATE_PASS,           // 薄顶盖build并入本pass（BL build先TLAS后同命令流程序序，下游唯一依赖=本pass
                                // 信号）——原独立NaniteThinCapPass形态的两写者记账在调度瞬态期暴露跨队列竞态窗（启动闪动案）。
                                // 必须先于所有RT pass构建（blackboard的"TLAS Storage"import在先）
    EMIT_DRAW_PASS,           //（CLAS_SELF_TEST_PASS/NANITE_THIN_CAP_PASS枚举项已退役：后续新pass不得插
                                //  TLAS与EMIT_DRAW_PASS之间破坏既有相对序）

	CLUSTER_LIGHTING_PASS,
	IBL_PASS,
	DEPTH_PASS,
	DEPTH_PYRAMID_PASS,
	POINT_SHADOW_PASS,
    DIRECTIONAL_SHADOW_PASS,
	CLIPMAP_PASS,
	G_BUFFER_PASS,
	SKY_PASS,                // 天空立户（12-09刀2）：紧跟G-Buffer=同附件域续画（emission直通光照路径保持不变，
	                         //   附件/纹理流程转正=后续重建项）。bSky材质专属（Depth/GBuffer排天），色附件LOAD/S续写
	G_BUFFER_THIN_PASS,      // 薄透明二次绘制，紧跟G-Buffer
	REPROJECTION_PASS,
    DEFERRED_LIGHTING_PASS,
	RESTIR_DI_PASS,
	RESTIR_GI_PASS,
	SVGF_PASS,
	SSSR_PASS,
	NRD_PASS,
	VOLUMETIRC_FOG_PASS,
	FORWARD_PASS,
    TRANSPARENT_PASS,
	CLIPMAP_VISUALIZE_PASS,
	PATH_TRACING_PASS,
	RAY_TRACING_BASE_PASS,
	BLOOM_PASS,
	FXAA_PASS,
	TAA_PASS,
	EXPOSURE_PASS,
	POST_PROCESSING_PASS,
	GIZMO_PASS,
	TEST_TRIANGLE_PASS,
    EDITOR_UI_PASS,
    PRESENT_PASS,

	PASS_TYPE_MAX_CNT,	//
};

enum MeshPassType	
{  
	MESH_DEPTH_PASS = 0,
	MESH_G_BUFFER_PASS,
	MESH_FORWARD_PASS,
    MESH_TRANSPARENT_PASS,
    MESH_G_BUFFER_THIN_PASS,        // 光栅阴影两槽(POINT_SHADOW/DIRECTIONAL)已随RT阴影转换退役(11-01)
    MESH_SKY_PASS,                  // 天空立户（12-09刀2）：槽过滤自动生效（EmitDraw按非空槽遍历）

	MESH_PASS_TYPE_MAX_CNT,	//
};

// 帧首剔除链刀4：表1列↔meshpass槽两本账对齐（判决资格SetVerdicts与合成CS push列号同源此映射，
// 资格判据逐列镜像各pass处理器OnCollectBatch/OnBuildDrawInfo的段级政策）
//   栏0=GBuffer（段级：bOpaque）/ 栏1=Depth（批级排天+段级：Op||Ma）/ 栏2=Forward（段级：bTranslucent）
//   / 栏3=Sky（段级：bSky）——视图维不在表（阴影共用深度栏）
constexpr uint32_t BinColOfMeshPass(uint32_t meshPassType)
{
    switch(meshPassType)
    {
        case MESH_G_BUFFER_PASS: return 0;
        case MESH_DEPTH_PASS:    return 1;
        case MESH_FORWARD_PASS:  return 2;
        case MESH_SKY_PASS:      return 3;
        default:                 return 0xFFFFFFFFu;    // transparent/thin槽未注册=无列
    }
}

class RenderPass
{
public:
	RenderPass() = default;
	~RenderPass() {};

	virtual void Init() {};

	virtual void Build(RDGBuilder& builder) {};

	virtual std::string GetName() { return "Unknown"; }

	virtual PassType GetType() = 0;

	bool IsEnabled()			{ return enable; }
	void SetEnable(bool enable) { this->enable = enable; }

private:
	bool enable = true;
};

// 12-08旧UI退役：PassWidget随widget清理删除——宏体清空（34个pass调用点零改动保留空占位）
#define EnablePassEditourUI()