#ifndef SET2_GLSL
#define SET2_GLSL

#include "defines.glsl"
#include "../set1/set1.glsl"

#if(ENABLE_RAY_TRACING != 0)
// AS描述符=依赖边合一——trace pass由.ReadAccelerationStructure
// 声明set2边（漏声明=RDG RequireSet2Entry编译期FATAL）；非trace pass本声明被reflect used探针豁免
//（extension随迁自原set1.glsl；ray_query.glsl只留函数族，声明先于此文件进作用域=家族common首行即set2）
#extension GL_EXT_ray_tracing : enable
#extension GL_EXT_ray_query : enable
#extension GL_NV_cluster_acceleration_structure : enable   // rayQueryGetIntersectionClusterIdNV（op5345；capability仅实际使用者携带——无fallback裁定，设备侧FATAL兜底）
layout(set = 2, binding = SET2_BINDING_TLAS) uniform accelerationStructureEXT TLAS;
#endif

// ===== 共享域 0-13（跨pass语义槽）=================================================================
// 照明域：ZBin灯剔除entry列表
// 每tile段=[count(已截断) | entry×ZBIN_LIGHTS_PER_TILE]；entry=(灯槽号<<24)|bin掩码(低24位,bit b=bin b)
// 消费端单bit测试(entry&binBit)内联z剔除；写者=ClusterLightingPass两子pass(TileCulling→BinCulling)
layout(set = 2, binding = SET2_BINDING_TILE_LIGHTS) buffer tile_lights {

    uint words[LIGHT_CLUSTER_WIDTH * LIGHT_CLUSTER_HEIGHT * (ZBIN_LIGHTS_PER_TILE + 1)];

} TILE_LIGHTS;

// 历史域：屏幕空间历史/跨帧纹理。DEPTH[0]="Depth" DEPTH[1]="Previous Depth"
// PYRAMID[0/1]="Depth Min"/"Depth Max" VELOCITY="G-Buffer Velocity"
// PRIMITIVE_INSTANCE_ID[0/1]="G-Buffer Primitive PrimitiveInstanceRow ID"/"History G-Buffer Primitive PrimitiveInstanceRow ID"
layout(set = 2, binding = SET2_BINDING_HISTORY_DEPTH)          uniform texture2D DEPTH[2];
layout(set = 2, binding = SET2_BINDING_HISTORY_DEPTH_PYRAMID)  uniform texture2D DEPTH_PYRAMID[2];
layout(set = 2, binding = SET2_BINDING_HISTORY_VELOCITY)       uniform texture2D VELOCITY;
layout(set = 2, binding = SET2_BINDING_HISTORY_PRIMITIVE_INSTANCE_ID)      uniform utexture2D PRIMITIVE_INSTANCE_ID[2];

// SC atlas绑定已随SC退役

// 照明域：volume light烘焙纹理（DDGI按"Volume Light Irradiance/Depth [id]"入图，动态索引）

// MESH_CARD_READBACKS已随SC退役

// gizmo私有（写入方：gizmo-init+culling三子pass的AddGizmoBox调试盒）
layout(set = 2, binding = SET2_BINDING_GIZMO_DRAW_DATA) buffer gizmoDrawData {

    RHIIndexedIndirectCommand command[4];
    GizmoBoxInfo boxes[MAX_GIZMO_PRIMITIVE_COUNT];
    GizmoSphereInfo spheres[MAX_GIZMO_PRIMITIVE_COUNT];
    GizmoLineInfo lines[MAX_GIZMO_PRIMITIVE_COUNT];
    GizmoBillboardInfo worldBillboards[MAX_GIZMO_PRIMITIVE_COUNT];

} GIZMO_DRAW_DATA;

// mesh剔除域读侧：簇行域只读视图（12-13侧表退役刀同位换绑——侧表三钥匙搬进簇行32B自由格，
// vert按gl_InstanceIndex=rowSlot自索引行格；各draw pass绑定本槽行域=RDG按名"Clusrter Draw Commands[i][j]"）。
// 原[6]=PointShadow一面一槽x6——光栅阴影11-01退役后四光栅vert全是[0]单元素，降为[1]；数组形态保留
layout(set = 2, binding = SET2_BINDING_CLUSTER_DRAW_INFOS_READ) readonly buffer cluster_row_keys {

    uvec4 pair[];   // pair[2*rowSlot+0].y=materialID@4 / pair[2*rowSlot+1].z=primitiveInstanceID@24 / .w=clusterID@28

} CLUSTER_ROW_KEYS[1];

// ===== mesh剔除域 =============================

// 侧表退役（12-13）：写侧b14/MESH_CLUSTER_DRAW_INFOS随三钥匙搬进簇行自由格一并退役；槽14留空不复用

// IndirectMeshDrawInfo/IndirectMeshDrawState两域退役（12-13清尸刀：旧CPU逐实例展开链死——
// 材质id现由配方直接烙行@8 firstInstance=emit_draw.comp firstInstance载荷；槽15/130留空不复用）

// caseA剔除计数头（12-06自DATAS独立：CPU commit写processSize族+GPU culling原子写
// drawSize/frustumCull/occlusionCull/execCount——写者方向分离后各自精确边；
// execCount=DGC gen的sequenceCount源(offsetof)，Execute读）
// ★12-15词表刀：旧IndirectMeshSetting/MESH_DRAW_SETTING退役（Setting残根+Indirect根齐迁Dgc；
// 成员setting→meta。块名带Block后缀=GLSL块名不得与块内成员类型MeshDgcMeta同名）
layout(set = 2, binding = SET2_BINDING_MESH_DGC_META) buffer MeshDgcMetaBlock {

    MeshDgcMeta meta;

} MESH_DGC_META[];

// ===== 帧首剔除链刀3：C层票据三件 =========================================
// 派发表=一活组件一行（CPU每帧烙定；C每工作组一行读）
layout(set = 2, binding = SET2_BINDING_PRIMITIVE_CULL_LIST) readonly buffer cull_dispatch_list {

    PrimitiveCullEntry entries[];

} PRIMITIVE_CULL_LIST;

// 票据流=剔除唯一产出（无序=atomicAdd发射序不定，消费侧无序消费）——★期2视图分段：
// 主视图区[0,MAX_PER_FRAME_PRIMITIVE_INSTANCE_SIZE)+阴影区[base,cap)（分址=注册表行ticketBase/ticketCap烙定，
// 饱和门在shader侧slot<view.ticketCap）
layout(set = 2, binding = SET2_BINDING_CULL_TICKETS) buffer cull_tickets {

    CullTicket tickets[TICKET_STREAM_TOTAL];

} CULL_TICKETS;

// 元数据头（CPU每帧烙count清计数器+GPU原子累加——写者方向分离各自精确边；★期2计数器域per-view数组化）
layout(set = 2, binding = SET2_BINDING_CULL_META) buffer cull_meta {

    PrimitiveCullMeta meta;

} CULL_META;

// ===== ★期2多视图：剔除视图注册表（CPU每帧烙SetCameraInfo钩子；消费者=C实例剔除/簇级走树/
// 消费窗按viewId读行——CAMERA硬编码单视图退化形退役）=====
// UE对照：FPackedView矩阵载荷+全管线一个HZB（InstanceCullingContext.h:102）+阴影视图HZB=nullptr纯视锥
// （ShadowSetup.cpp:2695）+SetCullingViewOverrides（LOD判据借主视图）
struct ViewDataRow
{
    Frustum frustum;        // 96B 六平面（FrustumIntersectSphere直喂；C++侧288B static_assert对账=域和280尾补16对齐）
    mat4 view;              // OcclusionCull直喂
    mat4 proj;              // OcclusionCull直喂
    vec4 pos;               // xyz=eye（簇LOD ProjectedEdgeScaleMin+遮挡测试）
    vec4 front;             // xyz=forward（ProjectedEdgeScaleMin视距轴）
    float near;
    float lodScale;         // 0.5×|proj[1][1]|×屏高/maxPixelsPerEdge（CPU烙定；阴影视图拷主视图）
    uint ticketBase;        // 票据窗基址（主视图=0）
    uint ticketCap;         // 票据窗容量（饱和门；主视图=B账本容量，阴影=SHADOW档）
    uint flags;             // bit0=hasHZB（阴影=0→跳遮挡测试纯视锥）
    uint hzbIndex;          // DEPTH_PYRAMID元素（主视图=1；atlas路由预留，shader现恒读[1]）
};

layout(set = 2, binding = SET2_BINDING_VIEW_REGISTRY) readonly buffer view_registry {

    ViewDataRow rows[];

} VIEW_REGISTRY;

// ===== 帧首剔除链刀2/4：判决表/配方表（循环1发桶写判决、循环2填配方；合成CS按列查）=====
// 判决块寻址=A行票binTableOffset（注册期定终身）+col×16+s；0xFFFF=INVALID
layout(set = 2, binding = SET2_BINDING_BIN_VERDICT_TABLE) buffer bin_verdict_table {

    uint cells[];

} BIN_VERDICT_TABLE;

layout(set = 2, binding = SET2_BINDING_BIN_RECIPE_TABLE) buffer bin_recipe_table {

    BinRecipe recipes[];

} BIN_RECIPE_TABLE;

// case A段64B行=文法token布局（驱动消费）——写者=本shader可见展开（instanceCount播种1）；
// [EXECUTION_SET@0][PUSH_CONSTANT@4(16B钥匙)][INDEX_BUFFER@24(官方VkBindIndexBufferIndirectCommandEXT
// =地址8B+size(u32)4B+indexType(u32)4B=16B流消费)][INDIRECT_INDEXED_DRAW@40(20B)]
// （@36流字段=VkIndexType误放0=UINT16→16位步长取索引→三角形全乱）
struct MeshDrawRow {
    uint pipelineIndex;      // @0  执行集下标
    uint pushVertexID;       // @4  push钥匙：VERTICES槽
    uint pushIndexID;        // @8  INDICES槽
    uint pushPrimitiveInstanceID;   // @12 B行号（PrimitiveInstance账本钥匙）
    uint pushPad;            // @16 push块第4槽
    uint ibAddressPad;       // @20 pad（ibAddress 8对齐）
    uint ibAddressLo;        // @24 模型合并IB设备地址lo
    uint ibAddressHi;        // @28 hi
    uint ibSize;             // @32 绑定范围字节（整IB，覆盖firstIndex取数窗口）
    uint ibIndexType;        // @36 VkIndexType（=1=UINT32）
    uint indexCount;         // @40
    uint instanceCount;      // @44 ←展开写者播种1
    uint firstIndex;         // @48
    uint vertexOffset;       // @52
    uint firstInstance;      // @56 材质id载荷
    uint tailPad;            // @60 pad到64B
};

layout(set = 2, binding = SET2_BINDING_MESH_DGC_DRAW_COMMANDS) buffer MeshDgcDrawCommands {   // ★12-15词表刀：旧IndirectMeshDrawCommands

    MeshDrawRow rows[MAX_PER_FRAME_PRIMITIVE_INSTANCE_SIZE];

} MESH_DRAW_COMMANDS[];

// CLUSTER_DRAW_DATAS(b18)/CLUSTER_GROUP_DRAW_DATAS(b20)声明退役——旧两级剔除输入台，
// 读者=culling_cluster两shader已删。绑定枚举/宏保留为惰性占位（RS条目删除有池爆前科）
// 簇段stream=32B行运行时域（traversal按可见(簇×摆放)紧凑写）——
// 行对齐文法token偏移：字节0=EXECUTION_SET(执行集下标) 字节4=pad；字节8起=VkDrawIndirectCommand
// {vertexCount@8,instanceCount@12,firstVertex@16,firstInstance@20}，即
// rows[2k]={执行集下标,pad,vertexCount,instanceCount} rows[2k+1]={firstVertex(0),firstInstance(=infos槽),pad,pad}；
// （字段按[DRAW@0]摆=驱动读instanceCount=0静默零绘制——token偏移决定字段绝对字节；
// 块内必须有rows[]运行时数组，裸a/b成员=全部写入塌缩到头32B[行0]仅剩1簇可画）
// C++侧ClusterDgcDrawRow(32B)同构
layout(set = 2, binding = SET2_BINDING_CLUSTER_DGC_DRAW_COMMANDS) buffer ClusterDgcDrawCommands {   // ★12-15词表刀：旧IndirectClusterDrawCommands

    uvec4 rows[];

} CLUSTER_DRAW_COMMANDS[];

// count=原始计数（traversal原子累加，可超档——诊断/看门狗源）；
// execCount=capped计数（=min(count,MAX_DGC_SEQUENCE_CAP)，过饱和门者各贡献1；Execute的sequenceCount读，
// ≤档位由构造保证）；16B对齐（C++侧ClusterDgcMeta同构，池化元素分址=MeshPassType下标）
// ★12-15词表刀：旧IndirectClusterMetaBlock/CLUSTER_BATCH_META（Batch残根）退役；成员内联=块名免Block后缀
layout(set = 2, binding = SET2_BINDING_CLUSTER_DGC_META) buffer ClusterDgcMeta {

    uint count;
    uint execCount;
    uint pad[2];

} CLUSTER_DGC_META[];

// ===== G-Buffer域 ================================

layout(set = 2, binding = SET2_BINDING_GBUFFER_DIFFUSE_METALLIC)      uniform texture2D G_BUFFER_DIFFUSE_TRANSPARENT;     // rgb=原始反照率(预乘透明)，a=metallic
layout(set = 2, binding = SET2_BINDING_GBUFFER_NORMAL_ROUGHNESS)     uniform texture2D G_BUFFER_NORMAL_SPECF;           // 八面体2x12位拼，A=specF
layout(set = 2, binding = SET2_BINDING_GBUFFER_EMISSION)              uniform texture2D G_BUFFER_EMISSION;               // RGBM编码
layout(set = 2, binding = SET2_BINDING_GBUFFER_SPECULAR_F0_ROUGHNESS) uniform texture2D G_BUFFER_SPECULAR_F0_ROUGHNESS;
layout(set = 2, binding = SET2_BINDING_GBUFFER_GEOMETRIC_NORMAL_AO)   uniform texture2D G_BUFFER_GEOMETRIC_NORMAL_AO;
layout(set = 2, binding = SET2_BINDING_GBUFFER_IOR)                   uniform texture2D G_BUFFER_IOR;                    // (η-1)/2，薄透明pass写
layout(set = 2, binding = SET2_BINDING_REPROJECTION_RESULT)           uniform texture2D REPROJECTION_RESULT;

layout(set = 2, binding = SET2_BINDING_FINAL_COLOR, rgba16f)      uniform image2D FINAL_COLOR;        // "Noisy HDR Color"（四号归一）
layout(set = 2, binding = SET2_BINDING_DI_DIFFUSE_COLOR, rgba16f) uniform image2D DI_DIFFUSE_COLOR;
layout(set = 2, binding = SET2_BINDING_DI_SPECULAR_COLOR, rgba16f) uniform image2D DI_SPECULAR_COLOR;

// ===== DDGI域 =====

// ===== 后处理通用域 =============================

layout(set = 2, binding = SET2_BINDING_IN_COLOR)         uniform texture2D IN_COLOR[];        // x2数组槽（bloom双输入），单输入用户取[0]
layout(set = 2, binding = SET2_BINDING_OUT_COLOR, rgba16f) uniform image2D OUT_COLOR;        // HDR中间色契约
layout(set = 2, binding = SET2_BINDING_POSTPROCESS_OUT, rgba8) uniform image2D POSTPROCESS_OUT;  // v3拆1：post_process的LDR输出

// Present编码域（12-07透光实验刀）：present收口=精确sRGB编码（NRD/compositor同构——他们FP16 linear
// 经compositor encode上屏）。UI在linear域混合后于此收口，bleed自此获得encode曲线放大。
layout(set = 2, binding = SET2_BINDING_PRESENT_LINEAR_IN)      uniform texture2D PRESENT_LINEAR_IN;
layout(set = 2, binding = SET2_BINDING_PRESENT_ENCODED_OUT, rgba8) uniform image2D PRESENT_ENCODED_OUT;
layout(set = 2, binding = SET2_BINDING_EXPOSURE_DATA) buffer exposure_data
{
    ExposureSetting setting;
    float luminance;                     // 计算得到的平均亮度
    float adaptedLuminance;              // 多帧渐进的亮度
    float _padding[2];
    uint histogramBuffer[256];           // 直方图数组
    uint readBackHistogramBuffer[256];   // 回读用的数组
} EXPOSURE_DATA;
layout(set = 2, binding = SET2_BINDING_IN_TEX_ARRAY)  uniform texture2D IN_TEX_ARRAY[6];     // PointShadow输入（6面）
layout(set = 2, binding = SET2_BINDING_OUT_TEX_ARRAY, rg32f) uniform image2D OUT_TEX_ARRAY[6];  // PointShadow输出
layout(set = 2, binding = SET2_BINDING_BRDF_LUT)       uniform texture2D BRDF_LUT;

// ===== 金字塔/深度域 45-46 ==========================================================================

layout(set = 2, binding = SET2_BINDING_DEPTH_PYRAMID_LAST_MIP)   uniform texture2D DEPTH_PYRAMID_LAST_MIP;
layout(set = 2, binding = SET2_BINDING_DEPTH_PYRAMID_CURRENT_MIP, r32f) uniform image2D DEPTH_PYRAMID_CURRENT_MIP;

// ===== ReSTIR DI域 =======================================

layout(set = 2, binding = SET2_BINDING_RESTIR_DI_SETTING) buffer restir_di_setting {
    RestirDISetting RESTIR_DI_SETTING;
};
layout(set = 2, binding = SET2_BINDING_RESTIR_DI_RESERVOIRS) buffer restir_di_reservoirs {
    DIReservoir RESTIR_DI_RESERVOIRS[];                 // 本帧新生成的Reservoir(以及时域合并的结果)
};
layout(set = 2, binding = SET2_BINDING_RESTIR_DI_PREV_RESERVOIRS) buffer restir_di_prev_reservoirs {
    DIReservoir RESTIR_DI_PREV_RESERVOIRS[];
};
layout(set = 2, binding = SET2_BINDING_RESTIR_DI_RESULT_RESERVOIRS) buffer restir_di_result_reservoirs {
    DIReservoir RESTIR_DI_RESULT_RESERVOIRS[];
};

// ===== ReSTIR GI域 51-56 ===========================================================================

layout(set = 2, binding = SET2_BINDING_RESTIR_GI_SETTING) buffer restir_gi_setting {
    RestirGISetting RESTIR_GI_SETTING;
};
layout(set = 2, binding = SET2_BINDING_RESTIR_GI_RESERVOIRS) buffer restir_gi_reservoirs {
    GIReservoir RESTIR_GI_RESERVOIRS[];
};
layout(set = 2, binding = SET2_BINDING_RESTIR_GI_PREV_RESERVOIRS) buffer restir_gi_prev_reservoirs {
    GIReservoir RESTIR_GI_PREV_RESERVOIRS[];
};
layout(set = 2, binding = SET2_BINDING_RESTIR_GI_RESULT_RESERVOIRS) buffer restir_gi_result_reservoirs {
    GIReservoir RESTIR_GI_RESULT_RESERVOIRS[];
};
layout(set = 2, binding = SET2_BINDING_GI_DIFFUSE_COLOR, rgba16f)  uniform image2D GI_DIFFUSE_LIGHT;
layout(set = 2, binding = SET2_BINDING_GI_SPECULAR_COLOR, rgba16f) uniform image2D GI_SPECULAR_LIGHT;

// ===== 太阳直射SIGMA域 104-106 ============================================================================
// "Sun Direct Noisy HDR"(b104写侧)：R=penumbra噪声影（0=lit，>0=挡+半影宽，NRD.hlsli:841口径；NRD
// gIn_Penumbra=Texture2D<float>读.x，故penumbra必须占R）/ GBA=不带影太阳直射（Merge取.gba）
// 写者=deferred_lighting_sun(sigmaPath=1)；b105/106=Merge读侧（applySunShadow=0时哑元绑定不读）

layout(set = 2, binding = SET2_BINDING_SUN_DIRECT_COLOR, rgba16f) uniform image2D SUN_DIRECT_COLOR;
layout(set = 2, binding = SET2_BINDING_SUN_DIRECT_TEX)   uniform texture2D SUN_DIRECT_TEX;
layout(set = 2, binding = SET2_BINDING_SUN_SHADOW_DENOISED) uniform texture2D SUN_SHADOW_DENOISED;
layout(set = 2, binding = SET2_BINDING_SUN_TRANSLUCENCY, rgba8) uniform image2D SUN_TRANSLUCENCY;   // 107 变体刀：lit旗标+透射色

// ===== SSSR域 57-63 ================================================================================

layout(set = 2, binding = SET2_BINDING_SSSR_HIT_RESULT, rgba16f)  uniform image2D SSSR_HIT_RESULT;     // trace到的命中信息
layout(set = 2, binding = SET2_BINDING_SSSR_HIT_COLOR, rgba16f)   uniform image2D SSSR_HIT_COLOR;      // trace到的radiance
layout(set = 2, binding = SET2_BINDING_SSSR_PDF, rgba16f)         uniform image2D SSSR_PDF;            // 已退役（pdf打包进SSSR_HIT_RESULT.w，20；声明保留配池RS全量布局
layout(set = 2, binding = SET2_BINDING_SSSR_RESOLVE, rgba16f)     uniform image2D SSSR_RESOLVE;        // resolve结果
layout(set = 2, binding = SET2_BINDING_SSSR_HISTORY, rgba16f)     uniform image2D SSSR_HISTORY;        // 已退役（filter时域fallback删除，20；声明保留配池RS全量布局
layout(set = 2, binding = SET2_BINDING_SSSR_IN_COLOR_PYRAMID)     uniform texture2D IN_COLOR_PYRAMID;
layout(set = 2, binding = SET2_BINDING_SSSR_REPROJECTION_RESULT)  uniform texture2D SSSR_REPROJECTION_RESULT;   // 已退役（filter专用，随filter删除）；声明保留配池RS全量布局

// ===== SVGF域 ====================================

layout(set = 2, binding = SET2_BINDING_SVGF_HISTORY_GBUFFER_NORMAL)   uniform texture2D HISTORY_G_BUFFER_NORMAL_ROUGHNESS;
layout(set = 2, binding = SET2_BINDING_SVGF_HISTORY_MOMENTS)          uniform texture2D HISTORY_MOMENTS;           // 前两维moments，第三维history length，第四维预滤波variance
layout(set = 2, binding = SET2_BINDING_SVGF_CURRENT_MOMENTS, rgba32f) uniform image2D CURRENT_MOMENTS;
layout(set = 2, binding = SET2_BINDING_SVGF_HISTORY_COLOR_VARIANCE)   uniform texture2D HISTORY_COLOR_VARIANCE;
layout(set = 2, binding = SET2_BINDING_SVGF_CURRENT_COLOR_VARIANCE, rgba16f) uniform image2D CURRENT_COLOR_VARIANCE[2];    // 需要pingpong

// ===== SurfaceCache域 69-74 已随SC整体退役=================================

// ===== NRD wrapper域 ==================

layout(set = 2, binding = SET2_BINDING_NRD_VIEW_Z, r32f)           uniform image2D NRD_VIEW_Z;
layout(set = 2, binding = SET2_BINDING_NRD_NORMAL, rgba8_snorm)    uniform image2D NRD_NORMAL;
layout(set = 2, binding = SET2_BINDING_NRD_OUT_DIFFUSE)            uniform texture2D NRD_OUT_DIFFUSE;
layout(set = 2, binding = SET2_BINDING_NRD_OUT_SPECULAR)           uniform texture2D NRD_OUT_SPECULAR;

// ===== pass私有 79-97 ==============================================================================

layout(set = 2, binding = SET2_BINDING_TAA_CURRENT_COLOR)       uniform texture2D CURRENT_COLOR;
layout(set = 2, binding = SET2_BINDING_TAA_HISTORY_COLOR)       uniform texture2D HISTORY_COLOR;
layout(set = 2, binding = SET2_BINDING_TAA_REPROJECTION_RESULT) uniform texture2D TAA_REPROJECTION_RESULT;
layout(set = 2, binding = SET2_BINDING_TAA_OUT_COLOR, rgba16f)  uniform image2D TAA_OUT_COLOR;
layout(set = 2, binding = SET2_BINDING_TAA_HISTORY_OUT, rgba16f) uniform image2D HISTORY_OUT;   // kernel直写下帧history

layout(set = 2, binding = SET2_BINDING_REPROJECTION_CURRENT_NORMAL)  uniform texture2D CURRENT_NORMAL;
layout(set = 2, binding = SET2_BINDING_REPROJECTION_HISTORY_NORMAL)  uniform texture2D HISTORY_NORMAL;
layout(set = 2, binding = SET2_BINDING_REPROJECTION_RESULT_OUT, rgba32f) uniform image2D REPROJECTION_RESULT_OUT;

layout(set = 2, binding = SET2_BINDING_FOG_VOXEL_CURRENT, rgba16f)    uniform image3D VOLUMETRIC_FOG_RAW;            // 未计算积分时的体素纹理
layout(set = 2, binding = SET2_BINDING_FOG_VOXEL_HISTORY, rgba16f)    uniform image3D VOLUMETRIC_FOG_RAW_HISTORY;    // 未计算积分时的历史帧
layout(set = 2, binding = SET2_BINDING_FOG_VOXEL_INTEGRATED, rgba16f) uniform image3D VOLUMETRIC_FOG_INTEGRAL;      // 积分体素纹理
layout(set = 2, binding = SET2_BINDING_FOG_VOXEL_OUT, rgba16f)        uniform image2D VOLUMETRIC_FOG_IMG;            // 输出纹理

layout(set = 2, binding = SET2_BINDING_CLIPMAP_A, rgba16f)   uniform image3D VXGI_CLIPMAP;
layout(set = 2, binding = SET2_BINDING_CLIPMAP_B) buffer vxgi_clipmap_buffer {
    ClipmapInfo clipmapInfo;
} VXGI_CLIPMAP_BUFFER;
layout(set = 2, binding = SET2_BINDING_CLIPMAP_C, rgba16f)   uniform image2D CLIPMAP_VISUALIZE_OUT;

layout(set = 2, binding = SET2_BINDING_RTB_A, rgba8)         uniform image2D RTB_OUT;
layout(set = 2, binding = SET2_BINDING_PT_A, rgba16f)        uniform image2D PT_OUT;
layout(set = 2, binding = SET2_BINDING_PT_B, rgba32f)        uniform image2D PT_HISTORY;
layout(set = 2, binding = SET2_BINDING_IBL_A, rgba16f)       uniform image2D IBL_OUT;

// ===== ReSTIR DI G-Buffer RW读槽 =====
layout(set = 2, binding = SET2_BINDING_RESTIR_DI_GBUFFER_DIFFUSE, rgba8)  uniform image2D RESTIR_DI_GBUFFER_DIFFUSE;
layout(set = 2, binding = SET2_BINDING_RESTIR_DI_GBUFFER_NORMAL, rgba8)    uniform image2D RESTIR_DI_GBUFFER_NORMAL;
layout(set = 2, binding = SET2_BINDING_RESTIR_DI_GBUFFER_EMISSION, rgba8)  uniform image2D RESTIR_DI_GBUFFER_EMISSION;
layout(set = 2, binding = SET2_BINDING_RESTIR_DI_GBUFFER_SPECF0, rgba8)   uniform image2D RESTIR_DI_GBUFFER_SPECF0;

// ===== 访问器（死访问器不计accessed——探针实证；引用set1的SAMPLER[]常驻全背书）====================

float FetchDepth(in vec2 coord) {
    return texture(sampler2D(DEPTH[0], SAMPLER[1]), coord).r;
}

float FetchDepthTex(in ivec2 pixel) {
    return texelFetch(DEPTH[0], pixel, 0).r;
}

float FetchPrevDepth(in vec2 coord) {
    return texture(sampler2D(DEPTH[1], SAMPLER[1]), coord).r;
}

float FetchPrevDepthTex(in ivec2 pixel) {
    return texelFetch(DEPTH[1], pixel, 0).r;
}

vec2 FetchVelocity(in vec2 coord) {
    return texture(sampler2D(VELOCITY, SAMPLER[1]), coord).rg;
}

vec2 FetchVelocityTex(in ivec2 pixel) {
    return texelFetch(VELOCITY, pixel, 0).rg;
}

uint FetchPrimitiveInstanceID(in vec2 coord) {
    return texture(usampler2D(PRIMITIVE_INSTANCE_ID[0], SAMPLER[1]), coord).r;
}

uint FetchPrimitiveInstanceIDTex(in ivec2 pixel) {
    return texelFetch(PRIMITIVE_INSTANCE_ID[0], pixel, 0).r;
}

// ===== 2d树遍历域 109-113=====
// NANITE_INSTANCES（b109瞬态名单）/NANITE_CLUSTER_INSTANCE_LISTS（b113簇名单）已随刀5退役
// （traversal改吃C层票据+资产表；槽号+RS条目留：池爆前科不删）

// 全局页字节体（raw u32流自描述——页头/簇地址行/各段基址都在页内；地址行字段偏移常量见cluster_cull.comp）
// ，
// 当时的止血=定长16M——若复现读0xFF/页读垃圾，修反射消费侧而非退回定长
layout(set = 2, binding = SET2_BINDING_NANITE_PAGES) buffer nanite_pages {

    uint byte[];

} NANITE_PAGES;

layout(set = 2, binding = SET2_BINDING_NANITE_HIERARCHY_NODES) readonly buffer nanite_hierarchy_nodes {

    NaniteHierarchyNode slot[];

} NANITE_HIERARCHY_NODES;

layout(set = 2, binding = SET2_BINDING_NANITE_HIERARCHY_ATTACHED) readonly buffer nanite_hierarchy_attached {

    uint slot[];        // {page:16,clusterInPage:16}（全局页号）

} NANITE_HIERARCHY_ATTACHED;

// ===== 帧首剔除链刀5：nanite资产表（b138；行=A行.naniteResourceEntry真值寻址；RNM上传期烙死恒定）=====
// roots=全局节点下标（走树种子）——b109瞬态名单的持久接替者
layout(set = 2, binding = SET2_BINDING_NANITE_ASSET_TABLE) readonly buffer nanite_asset_table {

    NaniteAssetRow rows[];

} NANITE_ASSET_TABLE;

// 帧首剔除链刀6软光栅三件退役（12-13清尸刀：候选簇流b139/可见位图b140/vis buffer b141——
// 软光栅vis路线12-12撤销（UE考古定案：软光栅=着色vis buffer服务不承担遮挡），终态=traversal叶端
// OcclusionCull直读DEPTH_PYRAMID[1]；shader文件vis_raster.comp/resolve.comp同日删除）

// ===== 刀3 CLAS域 115-119=====
// CLAS地址表（u64=uvec2；下标=全局簇下标=页簇基+簇内号；加载期烙死恒定）
layout(set = 2, binding = SET2_BINDING_NANITE_CLAS_ADDRESSES) readonly buffer nanite_clas_addresses {

    uvec2 address[];    // CLAS设备地址（薄顶盖引用数组/命中解页的稳定钥匙）

} CLAS_ADDRESSES;

// 页→簇基表（u32×全局页数：本页首簇的全局簇下标；packed引用{page,clusterInPage}解簇号钥匙）
layout(set = 2, binding = SET2_BINDING_NANITE_CLAS_PAGE_BASES) readonly buffer nanite_clas_page_bases {

    uint base[];

} CLAS_PAGE_BASES;

// 薄顶盖引用数组（uvec2；per-model区域，traversal原子append——CLAS设备地址序列=当帧切割簇）
layout(set = 2, binding = SET2_BINDING_NANITE_THIN_CAP_REFS) buffer nanite_thin_cap_refs {

    uvec2 refs[];

} THIN_CAP_REFS;

// 薄顶盖info块（16B/模型：{count原子,stride=8,ref区地址u64}=驱动BuildClustersBottomLevelInfoNV同构；
// count=writer线程DFS前自复位+原子append，TLAS pass的build直接消费）
struct NaniteThinCapInfo
{
    uint count;         // clusterReferencesCount（原子）
    uint stride;        // clusterReferencesStride（恒8=uvec2字节）
    uvec2 refAddress;   // clusterReferences（区域绝对地址）
};

layout(set = 2, binding = SET2_BINDING_NANITE_THIN_CAP_INFOS) buffer nanite_thin_cap_infos {

    NaniteThinCapInfo info[];

} THIN_CAP_INFOS;

// 模型→引用区域基（u32×模型数；下标=实例行thinCapIndex；加载期烙死）
layout(set = 2, binding = SET2_BINDING_NANITE_THIN_CAP_REGION_BASES) readonly buffer nanite_thin_cap_region_bases {

    uint base[];

} THIN_CAP_REGION_BASES;

// ===== RT切割域（12-05刀b：UE误差/遍历分CS——error CS写、walk CS读+自净）=====
// ★12-16票据化刀：b125/126（DESCRIPTORS/ROOTS）+b128（REG_RANGES）三槽退役空洞——
//   走树入口迁C层RT视图票据窗（票据→A行rtCard=卡映射→NANITE_ASSET_TABLE资产行根种子）；
//   槽号+RS条目留（b109/b113池爆前科纪律），GLSL块与C++buffer族随刀删除

// 卡切割误差（u32×卡行：asuint(float)位型——非负float的uint序=float序，UE InterlockedMin同款技巧；
// 语义=允许误差预算（小=苛求=细）：error CS按票据分类钳档后atomicMin，walk CS原子交换=认领+自净
// （NaN全1=无实例=比较恒false=零下探；每帧槽位化，注册期出生即写全1，walk交换恢复=N+2复用链条闭合；
//  ★12-16认领升级：全1同时=「virgin无票据」与「本帧已被认领」双义——error CS先行保证有票据必非NaN）
layout(set = 2, binding = SET2_BINDING_RT_CUT_ERRORS) buffer rt_cut_errors {

    uint errors[];

} RT_CUT_ERRORS;

// GPU链地址回流三槽（TLASUpdatePass patch CS=唯一消费者——
//   回写表读→实例buffer引用字段覆写，UE AllocateBLASCS缩水版；EXPLICIT时代dst=烙死地址输入，语义已翻转）
layout(set = 2, binding = SET2_BINDING_THIN_CAP_WRITEBACK) readonly buffer thin_cap_writeback {

    uvec2 thinCapWriteback[];   // u64×模型（2×u32小端）——IMPLICIT build本帧产出地址

} THIN_CAP_WRITEBACK;

layout(set = 2, binding = SET2_BINDING_TLAS_INSTANCE_BUFFER) buffer tlas_instance_patch_target {

    uint tlasInstanceWords[];   // 64B×实例=16×u32，blasReference在[14],[15]

} TLAS_INSTANCE_WORDS;

layout(set = 2, binding = SET2_BINDING_INSTANCE_MODEL_ROWS) readonly buffer instance_model_rows {

    uint instanceModelRow[];    // 实例i→回写表行（0xFFFFFFFF=非薄顶盖实例）

} INSTANCE_MODEL_ROWS;

#endif
