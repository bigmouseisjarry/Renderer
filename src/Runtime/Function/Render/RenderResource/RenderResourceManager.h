#pragma once

#include "Core/Math/Math.h"
#include "Core/Util/IndexAlloctor.h"
#include "Function/Global/Definations.h"
#include "Function/Render/RHI/RHIResource.h"
#include "Function/Render/RHI/RHIStructs.h"
#include "Function/Render/RenderResource/RenderStructs.h"
#include "Buffer.h"
#include "Function/Render/RenderResource/Sampler.h"
#include "Function/Render/RenderResource/Texture.h"
#include "RenderStructs.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

struct BindlessResourceInfo
{
    ResourceType resourceType = RESOURCE_TYPE_NONE;

	RHIBufferRef buffer;
	RHITextureViewRef textureView;
	RHISamplerRef sampler;
	//TODO 光追加速结构

	uint64_t bufferOffset = 0;	// 仅buffer使用
	uint64_t bufferRange = 0;
};

struct VolumeLightTextures
{
    TextureRef diffuseTex;       // 需要缓存G-Buffer信息才能做烘焙？
    TextureRef normalTex;
    TextureRef emissionTex;
    TextureRef positionTex;
    
    TextureRef radianceTex;
    TextureRef irradianceTex;
    TextureRef depthTex;
};

enum BindlessSlot
{
    BINDLESS_SLOT_POSITION = 0,
    BINDLESS_SLOT_NORMAL,
    BINDLESS_SLOT_TANGENT,
    BINDLESS_SLOT_TEXCOORD,
    BINDLESS_SLOT_COLOR,
    BINDLESS_SLOT_BONE_INDEX,
    BINDLESS_SLOT_BONE_WEIGHT,
    BINDLESS_SLOT_ANIMATION,
    BINDLESS_SLOT_INDEX,

    BINDLESS_SLOT_SAMPLER,
    BINDLESS_SLOT_TEXTURE_1D,
    BINDLESS_SLOT_TEXTURE_1D_ARRAY,
    BINDLESS_SLOT_TEXTURE_2D,
    BINDLESS_SLOT_TEXTURE_2D_ARRAY,
    BINDLESS_SLOT_TEXTURE_CUBE,
    BINDLESS_SLOT_TEXTURE_3D,

    BINDLESS_SLOT_MAX_ENUM,     //
};

enum PerFrameBindingID
{
    // set0 = 视图集
    SET0_BINDING_GLOBAL_SETTING = 0,
    SET0_BINDING_CAMERA,

    // set1 = bindless资源池集
    // 分组：数据表(0-7) / 静态资源(8) / 顶点流bindless池(9-17) / 采样器与纹理池
    // ★清尾刀（12-05）：全员显式值=GLSL set1/defines.glsl逐字对齐（自增枚举删中段名=全体重编号=
    // 当年池爆死的真机理）；退役槽=数字空洞+注释，编号永不复用
    SET1_BINDING_TLAS = 0,      // 槽位留空不复用，SetTLAS已删
    SET1_BINDING_PRIMITIVE_INSTANCES = 1,
    SET1_BINDING_MATERIAL = 2,
    SET1_BINDING_LIGHT = 3,
    SET1_BINDING_VERTEX = 4,
    // 5=MESH_CARD槽（SC退役空洞，名字已删）
    // 6=MESH_CLUSTER槽 / 7=MESH_CLUSTER_GROUP槽（v2页化退役空洞，12-05清尾刀已删名）
    SET1_BINDING_SKYBOX_IBL = 8,
    // SET1_BINDING_STBN 史注：三段⑥退役（当年GLSL defines同步重排，此注释位=历史）
    SET1_BINDING_BINDLESS_POSITION = 9,
    SET1_BINDING_BINDLESS_NORMAL = 10,
    SET1_BINDING_BINDLESS_TANGENT = 11,
    SET1_BINDING_BINDLESS_TEXCOORD = 12,
    SET1_BINDING_BINDLESS_COLOR = 13,
    SET1_BINDING_BINDLESS_BONE_INDEX = 14,
    SET1_BINDING_BINDLESS_BONE_WEIGHT = 15,
    SET1_BINDING_BINDLESS_ANIMATION = 16,
    SET1_BINDING_BINDLESS_INDEX = 17,
    SET1_BINDING_BINDLESS_SAMPLER = 18,
    SET1_BINDING_BINDLESS_TEXTURE_1D = 19,
    SET1_BINDING_BINDLESS_TEXTURE_1D_ARRAY = 20,
    SET1_BINDING_BINDLESS_TEXTURE_2D = 21,
    SET1_BINDING_BINDLESS_TEXTURE_2D_ARRAY = 22,
    SET1_BINDING_BINDLESS_TEXTURE_CUBE = 23,
    SET1_BINDING_BINDLESS_TEXTURE_3D = 24,
    // 25=DDGI_SETTING槽（volume light退役空洞，12-05清尾刀已删名）
    SET1_BINDING_SOBOL = 26,                        // Sobol-BND组3：Heitz三张整数LUT（尾部追加）
    SET1_BINDING_SCRAMBLING_TILE = 27,
    SET1_BINDING_RANKING_TILE = 28,
    SET1_BINDING_RT_RECORD = 29,                    // v2RT记录表（manager收集后帧初CPU写；query形态读源）
    SET1_BINDING_NANITE_OVERRIDE = 30,              // ★刀5退役：覆盖域平铺表死亡（槽号+RS条目留——池爆前科不删）
    SET1_BINDING_PRIMITIVES = 31,                   // ★拆分刀12-12：A账本独立缓冲（PrimitiveRow×MAX_PRIMITIVE_SIZE；B=b1 PRIMITIVE_INSTANCES.instances）
    SET1_BINDING_MAX_ENUM = 32,//
};

enum Set2BindingID
{
    // 共享域 0-13（跨pass语义槽）
    // ★清尾刀（12-05）：全员显式值=GLSL set2/defines.glsl逐字对齐（自增枚举删中段名=全体重编号=
    // 当年b6/b7条目删除池爆死的真机理）；退役槽=数字空洞+注释，编号永不复用。
    // 有RS占位AddEntry的退役名保留（池爆前科绕开法）：LIGHT_CLUSTER_GRID/INDEX(0/1)、
    // CLUSTER_DGC_DRAW_DATAS/GROUP_DATAS(17/19，旧名INDIRECT_*)、BIN_LIGHT_MASKS(103)、CLAS_SELF_TEST_OUT(120)
    SET2_BINDING_LIGHT_CLUSTER_GRID = 0,            // 已退役空条目（RS占位保留）
    SET2_BINDING_LIGHT_CLUSTER_INDEX = 1,           // 已退役空条目（RS占位保留）
    SET2_BINDING_HISTORY_DEPTH = 2,                 // x2
    SET2_BINDING_HISTORY_DEPTH_PYRAMID = 3,         // x2
    SET2_BINDING_HISTORY_VELOCITY = 4,              // 零读者在册（本轮未批删）
    SET2_BINDING_HISTORY_PRIMITIVE_INSTANCE_ID = 5,             // x2
    // 6=DIRECTIONAL_SHADOW / 7=POINT_SHADOW / 8=SURFACE_CACHE / 9=VOLUME_LIGHT_IRRADIANCE /
    // 10=VOLUME_LIGHT_DEPTH / 11=MESH_CARD_READBACK（光栅阴影/SC/volume light退役空洞，12-05清尾刀已删名）
    SET2_BINDING_GIZMO_DRAW_DATA = 12,              // RW_BUFFER
    SET2_BINDING_CLUSTER_DRAW_INFOS_READ = 13,      // x1：簇行域只读视图（12-13侧表退役刀同位换绑；原x6=PointShadow六面，阴影光栅退役后降）

    // mesh剔除域
    // 14=CLUSTER_DRAW_INFOS_WRITE：侧表写侧退役空洞（12-13侧表退役刀——三钥匙搬进簇行32B自由格）
    // 15=INDIRECT_MESH_DRAW_INFOS：剔除判定域退役空洞（12-13清尸刀——CPU逐实例展开链死，RS条目同删）
    SET2_BINDING_MESH_DGC_DRAW_COMMANDS = 16,       // ★12-15词表刀：旧INDIRECT_*/BATCH根收敛Dgc
    SET2_BINDING_CLUSTER_DGC_DRAW_DATAS = 17,       // 已退役空条目（RS占位保留；旧名INDIRECT_CLUSTER_DRAW_DATAS）
    SET2_BINDING_CLUSTER_DGC_DRAW_COMMANDS = 18,
    SET2_BINDING_CLUSTER_DGC_GROUP_DATAS = 19,      // 已退役空条目（RS占位保留；旧名INDIRECT_CLUSTER_GROUP_DATAS）

    // G-Buffer域
    SET2_BINDING_GBUFFER_DIFFUSE_METALLIC = 20,
    SET2_BINDING_GBUFFER_NORMAL_ROUGHNESS = 21,
    SET2_BINDING_GBUFFER_EMISSION = 22,
    SET2_BINDING_GBUFFER_SPECULAR_F0_ROUGHNESS = 23,
    SET2_BINDING_GBUFFER_GEOMETRIC_NORMAL_AO = 24,
    SET2_BINDING_GBUFFER_IOR = 25,
    // 26=DIRECTIONAL_DEPTH_HISTORY（退役空洞，已删名）
    SET2_BINDING_REPROJECTION_RESULT = 27,
    SET2_BINDING_FINAL_COLOR = 28,                  // RW rgba16f（"Noisy HDR Color"归一）
    SET2_BINDING_DI_DIFFUSE_COLOR = 29,             // RW
    SET2_BINDING_DI_SPECULAR_COLOR = 30,            // RW
    // 31-37=DDGI全家槽（退役空洞，12-05清尾刀已删名）

    // 后处理通用域
    SET2_BINDING_IN_COLOR = 38,                     // x2（count=1用户声明数组取[0]）
    SET2_BINDING_OUT_COLOR = 39,                    // RW rgba16f
    SET2_BINDING_POSTPROCESS_OUT = 40,              // RW rgba8（v3拆1：LDR输出）
    SET2_BINDING_EXPOSURE_DATA = 41,                // RW_BUFFER
    SET2_BINDING_IN_TEX_ARRAY = 42,                 // x6（零读者在册，本轮未批删）
    SET2_BINDING_OUT_TEX_ARRAY = 43,                // x6 RW rg32f（零读者在册，本轮未批删）
    SET2_BINDING_BRDF_LUT = 44,

    // 金字塔/深度域 45-46
    SET2_BINDING_DEPTH_PYRAMID_LAST_MIP = 45,
    SET2_BINDING_DEPTH_PYRAMID_CURRENT_MIP = 46,    // RW r32f

    // ReSTIR DI域
    SET2_BINDING_RESTIR_DI_SETTING = 47,            // RW_BUFFER
    SET2_BINDING_RESTIR_DI_RESERVOIRS = 48,         // RW_BUFFER
    SET2_BINDING_RESTIR_DI_PREV_RESERVOIRS = 49,    // RW_BUFFER
    SET2_BINDING_RESTIR_DI_RESULT_RESERVOIRS = 50,  // RW_BUFFER

    // ReSTIR GI域
    SET2_BINDING_RESTIR_GI_SETTING = 51,            // RW_BUFFER
    SET2_BINDING_RESTIR_GI_RESERVOIRS = 52,         // RW_BUFFER
    SET2_BINDING_RESTIR_GI_PREV_RESERVOIRS = 53,    // RW_BUFFER
    SET2_BINDING_RESTIR_GI_RESULT_RESERVOIRS = 54,  // RW_BUFFER
    SET2_BINDING_GI_DIFFUSE_COLOR = 55,             // RW
    SET2_BINDING_GI_SPECULAR_COLOR = 56,            // RW（零读者在册，本轮未批删）

    // SSSR域 57-63
    SET2_BINDING_SSSR_HIT_RESULT = 57,              // RW
    SET2_BINDING_SSSR_HIT_COLOR = 58,               // RW
    SET2_BINDING_SSSR_PDF = 59,                     // RW（已退役，声明保留配池RS全量布局）
    SET2_BINDING_SSSR_RESOLVE = 60,                 // RW
    SET2_BINDING_SSSR_HISTORY = 61,                 // RW（已退役，声明保留）
    SET2_BINDING_SSSR_IN_COLOR_PYRAMID = 62,
    SET2_BINDING_SSSR_REPROJECTION_RESULT = 63,     // （已退役，声明保留）

    // SVGF域
    SET2_BINDING_SVGF_HISTORY_GBUFFER_NORMAL = 64,
    SET2_BINDING_SVGF_HISTORY_MOMENTS = 65,
    SET2_BINDING_SVGF_CURRENT_MOMENTS = 66,         // RW rgba32f
    SET2_BINDING_SVGF_HISTORY_COLOR_VARIANCE = 67,
    SET2_BINDING_SVGF_CURRENT_COLOR_VARIANCE = 68,  // x2 RW rgba16f
    // 69-74=SC_CACHE全家槽（SC退役空洞，12-05清尾刀已删名）

    // NRD wrapper域
    SET2_BINDING_NRD_VIEW_Z = 75,                   // RW r32f
    SET2_BINDING_NRD_NORMAL = 76,                   // RW rgba8_snorm
    SET2_BINDING_NRD_OUT_DIFFUSE = 77,
    SET2_BINDING_NRD_OUT_SPECULAR = 78,

    // pass私有 79-97
    SET2_BINDING_TAA_CURRENT_COLOR = 79,
    SET2_BINDING_TAA_HISTORY_COLOR = 80,
    SET2_BINDING_TAA_REPROJECTION_RESULT = 81,
    SET2_BINDING_TAA_OUT_COLOR = 82,                // RW rgba16f
    SET2_BINDING_TAA_HISTORY_OUT = 83,              // RW rgba16f
    SET2_BINDING_REPROJECTION_CURRENT_NORMAL = 84,
    SET2_BINDING_REPROJECTION_HISTORY_NORMAL = 85,
    SET2_BINDING_REPROJECTION_RESULT_OUT = 86,      // RW rgba32f
    SET2_BINDING_FOG_VOXEL_CURRENT = 87,            // RW rgba16f 3D
    SET2_BINDING_FOG_VOXEL_HISTORY = 88,            // RW rgba16f 3D
    SET2_BINDING_FOG_VOXEL_INTEGRATED = 89,         // RW rgba16f 3D
    SET2_BINDING_FOG_VOXEL_OUT = 90,                // RW rgba16f 2D
    SET2_BINDING_CLIPMAP_A = 91,                    // RW rgba16f 3D
    SET2_BINDING_CLIPMAP_B = 92,                    // RW_BUFFER
    SET2_BINDING_CLIPMAP_C = 93,                    // RW rgba16f 2D
    SET2_BINDING_RTB_A = 94,                        // RW rgba8
    SET2_BINDING_PT_A = 95,                         // RW rgba16f
    SET2_BINDING_PT_B = 96,                         // RW rgba32f
    SET2_BINDING_IBL_A = 97,                        // RW rgba16f

    // ReSTIR DI G-Buffer RW读槽 98-101
    SET2_BINDING_RESTIR_DI_GBUFFER_DIFFUSE = 98,    // RW rgba8
    SET2_BINDING_RESTIR_DI_GBUFFER_NORMAL = 99,     // RW rgba8
    SET2_BINDING_RESTIR_DI_GBUFFER_EMISSION = 100,  // RW rgba8
    SET2_BINDING_RESTIR_DI_GBUFFER_SPECF0 = 101,    // RW rgba8

    // ZBin灯剔除域
    SET2_BINDING_TILE_LIGHTS = 102,                 // RW_BUFFER（每tile段=[count|entry×32]）
    SET2_BINDING_BIN_LIGHT_MASKS = 103,             // 已退役空条目（RS占位保留）

    // 太阳直射SIGMA域 1
    SET2_BINDING_SUN_DIRECT_COLOR = 104,            // RW rgba16f
    SET2_BINDING_SUN_DIRECT_TEX = 105,
    SET2_BINDING_SUN_SHADOW_DENOISED = 106,
    SET2_BINDING_SUN_TRANSLUCENCY = 107,            // RW rgba8（TRANSLUCENCY变体：x=lit旗标/yzw=透射色）

    // AS描述符=依赖边合一（reflect used探针自动区分trace/non-trace
    // pass；漏声明=RequireSet2Entry编译期FATAL——当年Temporal Reuse/Sun漏边形态灭绝）
    SET2_BINDING_TLAS = 108,                        // ACCELERATION_STRUCTURE_KHR

    // Nanite全局资源（manager上传；遍历pass=树侧唯一生产者）
    SET2_BINDING_NANITE_INSTANCE_TABLE = 109,       // ★刀5退役（b109瞬态名单死亡；槽号+RS条目留——池爆前科不删）
    SET2_BINDING_NANITE_PAGES = 110,                // RW_BUFFER（全局页字节体128KB×页数）
    SET2_BINDING_NANITE_HIERARCHY_NODES = 111,      // RW_BUFFER（144B/节点fanout4森林）
    SET2_BINDING_NANITE_HIERARCHY_ATTACHED = 112,   // RW_BUFFER（{page:16,clusterInPage:16}全局页号）
    SET2_BINDING_NANITE_CLUSTER_INSTANCE_LISTS = 113, // ★刀5退役（簇实例名单死亡；槽号+RS条目留——池爆前科不删）
    // 114=NANITE_VISBUFFER槽（UE对齐刀后退役空洞，12-05清尾刀已删名）

    // 加载期CLAS池地址表+每帧薄顶盖喂数（traversal=唯一生产者）
    SET2_BINDING_NANITE_CLAS_ADDRESSES = 115,       // u64×全局簇数（加载期烙死；{页簇基+簇号}→CLAS设备地址）
    SET2_BINDING_NANITE_CLAS_PAGE_BASES = 116,      // u32×全局页数（页→全局簇基下标；packed引用解簇号钥匙）
    SET2_BINDING_NANITE_THIN_CAP_REFS = 117,        // uvec2 RW（薄顶盖引用数组，per-model区域，本帧槽buffer）
    SET2_BINDING_NANITE_THIN_CAP_INFOS = 118,       // RW（16B/模型{count原子,stride=8,u64 ref区地址}，驱动BuildClustersBottomLevelInfoNV同构）
    SET2_BINDING_NANITE_THIN_CAP_REGION_BASES = 119,// u32×模型数（模型→引用区域基，加载期烙死）
    SET2_BINDING_CLAS_SELF_TEST_OUT = 120,          // 惰性占位（槽位/RS条目保留勿删——池爆前科；探针pass已退役）

    // GPU链地址回流三槽（patch CS=TLASUpdatePass专属消费者）
    SET2_BINDING_THIN_CAP_WRITEBACK = 121,          // u64×模型（IMPLICIT回写表；EXPLICIT时代=烙死dst，语义翻转为输出）
    SET2_BINDING_TLAS_INSTANCE_BUFFER = 122,        // 64B×实例（TLAS实例buffer，patch CS覆写blasReference字段）
    SET2_BINDING_INSTANCE_MODEL_ROWS = 123,         // u32×实例（实例→回写表行旁表，0xFFFFFFFF=非薄顶盖）

    // 簇段批元数据（stream沿用b18旧绑定身份；x1024元素分址=MeshPassType下标）
    SET2_BINDING_CLUSTER_DGC_META = 124,            // {counts,bases}×64/批（CPU帧首清零+烙基址；traversal读bases/写counts；旧名CLUSTER_BATCH_META）

    // RT切割域（12-05刀b：TLASUpdatePass内rt_cut两CS——误差CS+走树CS，UE误差/遍历分CS结构）
    // ★12-16票据化刀：b125/126/128退役空洞（DESCRIPTORS/ROOTS/REG_RANGES）——走树入口迁C层RT视图
    //   票据窗（卡映射=A行rtCard、根=NANITE_ASSET_TABLE资产行）；槽号+RS条目留（b109/b113池爆前科纪律）
    SET2_BINDING_RT_CUT_DESCRIPTORS = 125,          // 退役空洞（12-16票据化刀）
    SET2_BINDING_RT_CUT_ROOTS = 126,                // 退役空洞（12-16票据化刀）
    SET2_BINDING_RT_CUT_ERRORS = 127,               // u32×卡行：asuint位型atomicMin（NaN全1=最粗；walk原子交换=认领+自净）
    SET2_BINDING_RT_CUT_REG_RANGES = 128,           // 退役空洞（12-16票据化刀）
    SET2_BINDING_MESH_DGC_META = 129,               // 32B×槽：caseA剔除计数头（12-06自DATAS独立；旧名INDIRECT_MESH_SETTING——12-15词表刀Setting→Meta=块内实装对齐）
    // 130=INDIRECT_MESH_SECTION_STATES：Section状态域退役空洞（12-13清尸刀——同上，RS条目同删）

    // Present编码域（12-07透光实验刀：encode从"无"挪到present收口=NRD/compositor同构）
    SET2_BINDING_PRESENT_LINEAR_IN = 131,           // TEXTURE rgba16f（Final LDR=ACES线性域直读）
    SET2_BINDING_PRESENT_ENCODED_OUT = 132,         // RW rgba8（精确sRGB编码输出，喂present blit）

    // 帧首剔除链刀2：判决表/配方表（CPU循环1/2写，合成CS读——RDG导入式消费）
    SET2_BINDING_BIN_VERDICT_TABLE = 133,           // u32×判决块：[组件块][pass栏][段]→0xFFFF|表2下标
    SET2_BINDING_BIN_RECIPE_TABLE = 134,            // BinRecipe 48B×桶（桶号=下标；RRM桶分配器发放）

    // 帧首剔除链刀3：C层票据三件（PrimitiveCullPass独占写者；消费者=刀4合成/刀5走树）
    SET2_BINDING_PRIMITIVE_CULL_LIST = 135,          // PrimitiveCullEntry 8B×参测primitive（CPU每帧烙，组件自报直连）
    SET2_BINDING_CULL_TICKETS = 136,                // CullTicket 8B×可见实例（GPU原子发射，无序）
    SET2_BINDING_CULL_META = 137,                   // PrimitiveCullMeta 1544B（★期2计数器域per-view数组化；CPU烙count清零+GPU原子按viewId累加）
    SET2_BINDING_NANITE_ASSET_TABLE = 138,          // ★刀5：NaniteAssetGpuRow 68B×行（RNM上传期烙死；A行.naniteResourceEntry寻址）

    // 139/140/141=NANITE_CANDIDATES/RESOLVE_FLAGS/VIS_BUFFER：刀6软光栅三件退役空洞（12-13清尸刀——
    // 软光栅vis路线12-12撤销：UE考古定案软光栅=着色vis buffer服务不承担遮挡；槽号留空不复用）

    SET2_BINDING_VIEW_REGISTRY = 142,               // ★期2多视图：ViewDataRow×128（CPU每帧烙SetCameraInfo钩子；C/簇级/消费窗读）
    SET2_BINDING_MAX_ENUM = 143,//
};

static uint32_t BindlessSlotToPerFrameBinding(BindlessSlot slot) { return slot + (uint32_t)SET1_BINDING_BINDLESS_POSITION; }


// FRenderResource是对Render线程的资源抽象，对应的FRHIResource是对RHI线程的资源抽象，有一个封装的关系
// 有相当多的子类继承
// FRenderResource也规定了一组简单的初始化和销毁用的RHI接口，对于RHI资源的操作会入队到对应线程执行（异步）
// 简单起见就不做了，只对RHI资源做必要的封装，RenderResource文件夹下的各个类作为上层渲染资源的抽象

// 主要用于bindless绑定分配等全局的资源分配和管理
class RenderResourceManager
{
public:
    RenderResourceManager() = default;
    ~RenderResourceManager() {};

    void Init();    

    void Destroy();

    uint32_t AllocateMaterialID()                           { return multiFrameResource.materialBuffer.Allocate(); }      
    void ReleaseMaterialID(uint32_t id)                     { multiFrameResource.materialBuffer.Release(id); }  
    
    uint32_t AllocatePointLightID()                         { return pointLightIDAlloctor.Allocate(); }      
    void ReleasePointLightID(uint32_t id)                   { pointLightIDAlloctor.Release(id); }  

    uint32_t AllocateVolumeLightID()                        { return volumeLightIDAlloctor.Allocate(); }
    void ReleaseVolumeLightID(uint32_t id)                  { volumeLightIDAlloctor.Release(id); }

    uint32_t AllocateVertexID()                             { return multiFrameResource.vertexBuffer.Allocate(); }
    void ReleaseVertexID(uint32_t id)                       { multiFrameResource.vertexBuffer.Release(id); }

    // ===== 帧首剔除链刀2：判决表/配方表（桶分配器照AllocateMaterialID模式；表体=常驻CPU可写缓冲）=====
    uint32_t AllocateBin()                                  { return binIdAllocator.Allocate(); }
    void ReleaseBin(uint32_t bin)                           { binIdAllocator.Release(bin); }
    auto& GetVerdictTable()                                 { return verdictTableBuffer; }
    auto& GetRecipeTable()                                  { return recipeTableBuffer; }
    RHIBufferRef GetVerdictTableBuffer()                    { return verdictTableBuffer.buffer; }
    RHIBufferRef GetRecipeTableBuffer()                     { return recipeTableBuffer.buffer; }

    uint32_t AllocateBindlessID(const BindlessResourceInfo& resoruceInfo, BindlessSlot slot);
    void ReleaseBindlessID(uint32_t id, BindlessSlot slot);   
  
    RHITextureRef GetIBLTexture(uint32_t id)                { return multiFrameResource.skyboxIBLTexuture[id]->texture; }
    RHITextureRef GetDepthTexture()                         { return multiFrameResource.depthTexture[0]->texture; }
    RHITextureRef GetPrevDepthTexture()                     { return multiFrameResource.depthTexture[1]->texture; }
    RHITextureRef GetDepthPyramidTexture(uint32_t id)       { return multiFrameResource.depthPyramidTexture[id]->texture; }
    RHITextureRef GetVelocityTexture()                      { return multiFrameResource.velocityTexture->texture; }
    RHITextureRef GetPrimitiveInstanceIDTexture()           { return multiFrameResource.primitiveInstanceIDTexture[0]->texture; }
    RHITextureRef GetPrevPrimitiveInstanceIDTexture()       { return multiFrameResource.primitiveInstanceIDTexture[1]->texture; }
    RHITextureRef GetNormalTexture()                        { return multiFrameResource.gbufferNormalTexture[0]->texture; }
    RHITextureRef GetPrevNormalTexture()                    { return multiFrameResource.gbufferNormalTexture[1]->texture; }
    RHITextureRef GetStableHDRColorTexture(uint32_t slot);

    void SetRenderGlobalSetting(const RenderGlobalSetting& globalSetting);
    // SetTLAS已退役：AS描述符随set2边逐pass写
    void SetCameraInfo(const CameraInfo& cameraInfo);
    // ★期2多视图：剔除视图注册表读口（pass侧RDG Import+按viewId消费；count=本帧已注册视图数）
    RHIBufferRef GetViewRegistryBuffer(uint32_t slot)   { return perFrameResources[slot].viewRegistryBuffer.buffer; }
    uint32_t GetViewCount(uint32_t slot)                { return perFrameResources[slot].viewCount; }
    void SetDirectionalLightInfo(const DirectionalLightInfo& directionalLightInfo);
    void SetPointLightInfo(const PointLightInfo& pointLightInfo, uint32_t gpuSlot);
    void SetVolumeLightInfo(const VolumeLightInfo& volumeLightInfo, uint32_t volumeLightID);
    void SetVolumeLightSetting(uint32_t volumeLightCnt, const uint32_t* volumeLightIDs);     
    void SetVolumeLightTextures(const VolumeLightTextures& volumeLightTextures, uint32_t volumeLightID);
    void SetLightSetting(const LightSetting& lightSetting);
    void SetMaterialInfo(const MaterialInfo& materialInfo, uint32_t materialID);
    void SetVertexInfo(const VertexInfo& vertexInfo, uint32_t vertexID);

    // v2RT记录表buffer回注——buffer本体归RenderRayTraceManager（RT域资产，Init晚于本类），
    // 创建后经此把描述符写进set1 b29（池集布局已含该条目，此处只补描述符；Init期调用=无在飞风险）
    void SetRTRecordBuffer(RHIBufferRef buffer);
    // SetNaniteOverrideBuffer已随刀5退役（set1 b30覆盖域平铺表死亡——槽号+RS条目留，池爆前科不删）
    void BindPrimitiveInstanceBuffer(uint32_t frameSlot, RHIBufferRef buffer);     // set1 b1延迟回注（B账本迁RMM后由RMM::Init逐帧槽调用）
    void BindPrimitiveBuffer(uint32_t frameSlot, RHIBufferRef buffer);  // ★拆分刀12-12：set1 b31延迟回注（A账本独立缓冲）
    void SetGizmoDataCommand(void* data, int size);

    RHIShaderRef GetOrCreateRHIShader(const std::string& path, ShaderFrequency frequency, const std::string& entry = "main");
    RHIBufferRef GetTileLightsBuffer();          
    RHIBufferRef GetGizmoDataBuffer();
    RHIBufferRef GetSurfaceTileBuffer();

    RHIRootSignatureRef GetPerFrameRootSignature()  { return perFrameRootSignature; }
    RHIDescriptorSetRef GetPerFrameDescriptorSet();
    RHIRootSignatureRef GetBindlessRootSignature()   { return bindlessRootSignature; }      
    RHIDescriptorSetRef GetPoolDescriptorSet();       
    RHIRootSignatureRef GetSet2RootSignature()       { return set2RootSignature; }         

private:
    std::unordered_map<std::string, RHIShaderRef> shaderMap;    // 全局统一的着色器创建，假定文件路径唯一索引一个着色器

private:
    // 每帧都单独需要的资源（持续更新）
    struct PerFrameResource
    {
        RHIDescriptorSetRef descriptorSet;
        RHIDescriptorSetRef poolDescriptorSet;        

        // 每帧都完全重构的buffer
        // 上一帧还在渲染时下一帧也可能在录制了，因此对每一帧有单独的buffer

        ArrayBuffer<uint32_t, LIGHT_CLUSTER_WIDTH * LIGHT_CLUSTER_HEIGHT * (ZBIN_LIGHTS_PER_TILE + 1)> tileLightsBuffer;  
    
        // 有固定槽位分配的buffer，且更新频率高
        Buffer<CameraInfo> cameraBuffer;
        Buffer<ViewRegistryBlock> viewRegistryBuffer;   // ★期2多视图：剔除视图注册表（SetCameraInfo钩子烙行0=主视图；FIF双槽）
        uint32_t viewCount = 0;                         // 本帧已注册视图数（期2=1主视图；期3阴影灯面注册递增）
        // objectBuffer已随12-05实例层归位刀迁RenderMeshManager（b1=BindPrimitiveInstanceBuffer延迟回注）
        Buffer<LightInfo> lightBuffer;
        // volumeLightSettingsBuffer已随set1 b25退役槽清尾刀删除（12-05；SetVolumeLight*上传函数=休眠空壳）
        Buffer<GizmoDrawData> gizmoBuffer = Buffer<GizmoDrawData>(RESOURCE_TYPE_RW_BUFFER | RESOURCE_TYPE_INDIRECT_BUFFER);     // GizmoPass
    };
    std::array<PerFrameResource, FRAMES_IN_FLIGHT> perFrameResources;

    // TODO 哪些资源需要创建多份，做cpu数据传输和gpu计算的并行处理？
    struct MultiFrameResource
    {

        // 有固定槽位分配的buffer，且更新频率低
        Buffer<RenderGlobalSetting> globalSettingBuffer;
        // meshClusterBuffer已随set1 b6/b7退役槽清尾刀删除（12-05；零上传零读者）
        ArrayBuffer<MaterialInfo, MAX_PER_FRAME_RESOURCE_SIZE> materialBuffer;
        ArrayBuffer<VertexInfo, MAX_PER_FRAME_RESOURCE_SIZE> vertexBuffer;

 
        std::array<TextureRef, 2> skyboxIBLTexuture;    // diffuse, specular
        std::array<TextureRef, 2> depthTexture;         // 本帧，上一帧
        std::array<TextureRef, 2> depthPyramidTexture;  // MIN, MAX 
        TextureRef velocityTexture;
        TextureRef sobolTexture;                    // Sobol-BND组3：256x256基序列（UNORM直读整数）
        TextureRef scramblingTileTexture;           // 128x1024，3D层按HRP扁平序平铺
        TextureRef rankingTileTexture;              // 128x1024，同上
        std::array<TextureRef, 2> primitiveInstanceIDTexture;      // 本帧，上一帧
        std::array<TextureRef, 2> gbufferNormalTexture; // 本帧，上一帧：G-Buffer Normal的历史对
        std::array<TextureRef, 2> stableHDRColorTexture;    // 最终颜色乒乓：TAA直写physical[parity]（无Copy），经语义访问器(0=本帧,1=上一帧)访问
        std::vector<SamplerRef> samplers; 
    };
    MultiFrameResource multiFrameResource;

    // 全部的资源索引分配器
    std::array<IndexAlloctor, BINDLESS_SLOT_MAX_ENUM> bindlessIDAlloctor;
    IndexAlloctor pointLightIDAlloctor;
    IndexAlloctor volumeLightIDAlloctor;

    // ===== 帧首剔除链刀2：判决表/配方表（帧无关常驻；变更驱动写+每帧自愈填）=====
    // 判决表：[组件块][pass栏][段]扁平布局——binTableOffset=componentID×DGC_BIN_PASS_COUNT×MAX_SECTION_COUNT
    ArrayBuffer<uint32_t, MAX_PRIMITIVE_SIZE * DGC_BIN_PASS_COUNT * MAX_SECTION_COUNT_PER_COMPONENT> verdictTableBuffer;    // 表1
    ArrayBuffer<BinRecipe, MAX_BIN_COUNT> recipeTableBuffer;        // 表2
    IndexAlloctor binIdAllocator{MAX_BIN_COUNT};

    // 逐帧资源的根签名
    RHIRootSignatureRef perFrameRootSignature;
    RHIRootSignatureRef bindlessRootSignature;       
    RHIRootSignatureRef set2RootSignature;           

    // 图标纹理
    std::vector<TextureRef> icons;
    GlobalIconInfo iconInfo;

    void InitGlobalResources(); // 负责创建全局（帧间）的渲染资源
    void LoadIcons();           // 加载图标资源
};