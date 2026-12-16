#pragma once

#include "Core/Math/BoundingBox.h"
#include "Core/Math/Math.h"
#include "Function/Global/Definations.h"
#include "Function/Render/RHI/RHIStructs.h"

#include <array>
#include <cstdint>
#include <memory>

// 声明各类在GPU和CPU间传递信息的数据结构
// 注意buffer的字节对齐问题

struct GlobalIconInfo           // 图标的bindless索引
{
    // uint32_t documentationIcon;
    // uint32_t worldIcon;
    // uint32_t entityIcon;
    uint32_t cameraIcon;
    uint32_t directionalLightIcon;
    uint32_t pointLightIcon;
    // uint32_t spotLightIcon;
    // uint32_t skyLightIcon;
    // uint32_t materialIcon;
    // uint32_t textIcon;
    // uint32_t decalIcon;
    // uint32_t postProcessVolumeIcon;
    // uint32_t exponentialHeightFogIcon;
    // uint32_t volumetricCloudIcon;
    // uint32_t atmosphericFogIcon;
    // uint32_t skyAtmosphereIcon;

};

struct RenderGlobalSetting
{
    uint32_t skyboxMaterialID = 0;      //天空盒的材质ID
    uint32_t clusterInspectMode = 0;    //cluster渲染使用的模式
    uint32_t totalTicks = 0;            //运行帧数
    float totalTickTime = 0;            //运行时间
    float minFrameTime = 0;             //最小帧用时，毫秒单位
    float rayTracingOffset = 0.05f;     //由于虚拟几何体gbuffer和光追不一致导致需要添加偏移

    GlobalIconInfo icons;
    
};

struct CameraInfo 
{
    Mat4 view;
    Mat4 proj;
    Mat4 viewProj;
    Mat4 prevView;
    Mat4 prevProj;
    Mat4 prevViewProj;
    Mat4 invView;
    Mat4 invProj;

    Vec3 pos;           //世界坐标
    float _padding0;

    Vec3 front;
    float _padding1;
    Vec3 up;
    float _padding2;
    Vec3 right;
    float _padding3;

    float near;
    float far;
    float fov;
    float aspect;

    Frustum frustum;    //视锥，用于计算剔除

};

// ★A/B双层记账（12-09 对齐UE GPUScene两级行：A=FPrimitiveSceneData / B=FInstanceSceneData）
// A=组件行（每组件1行：公摊数据+实例区间地址票）/ B=实例行（每实例1行恒存在——单摆放组件=N=1退化形态）
// primitiveInstanceID 语义=B行号（实例号）；单实例物分配时A/B各占一行，语义与旧图元号连续
// 帧首剔除链重建刀1：B行瘦身为 model+componentIndex（prevModel→A行prevBase推导/球→资产局部球推导/
// overrideBase→走A行间接/box·modelScale·debugData死）；A行=组件级寻址枢纽（钥匙1+表1票）

// A账本：组件行
struct PrimitiveRow
{
    Mat4 baseTransform;             // 组件基准变换（实例world=local×base；单摆放组件=其世界变换）
    Mat4 prevBaseTransform;         // ★上帧基变换：prevWorld=此×B行model（替代B行prevModel；静态摆放下正确）
                                    // （overrideBase已随刀5退役：材质解析改道表1/表2两本账）
    uint32_t animationID;           // 保留位（当前恒0零读者；动画回归时落A——组件级属性）
    uint32_t instanceOffset;        // ★地址票：本组件B行区间基址
    uint32_t numInstances;          // ★地址票：区间长度（ISM=N，普通组件=1）
    BoundingSphere sphere;          // 资产局部包围球（刀1语义改：逐实例球由C推导=此×world；B行不再存副本）
    BoundingBox box;                // 资产局部包围盒（同上语义；GPU读者已删——新C只用球）
    Vec4 debugData;                 // debug
    uint32_t naniteResourceEntry;   // ★钥匙1：nanite资源入口（0xFFFFFFFF=传统组件=路由位；刀5走树入口）
    uint32_t binTableOffset;        // ★表1票：判决块在RRM缓冲起点（刀2启用；注册期定终身不变）
    uint32_t meshPassMask;          // ★表1票：有效pass栏位掩码（快筛用；寻址不依赖）
    uint32_t sectionCount;          // ★表1票：段数（传统遍历边界/nanite段根循环边界）
    // ★RT票据化刀：RT卡映射（0xFFFFFFFF=无RT表示=不参RT票据）——nanite组件OnUpdate写=model.GetClusterWritebackRow()
    //（异步RT注册未定=INVALID→C层bit1过滤跳过，下帧自愈=UE"几何未就绪→skip"同位）；
    // 原RegisterNaniteCutCard每帧注册流/cutRegRanges表（b128）随刀退役——映射落A行=一次性事实非每帧流
    uint32_t rtCard = 0xFFFFFFFFu;  // NSDMI=INVALID：ISM/Skybox/componentRow={}默认出生即不参RT（防rtCard=0误路由卡0）
};

// B账本：实例行（primitiveInstanceID 所指）
struct PrimitiveInstanceRow
{
    Mat4 model;                     // 世界变换（=local×A.baseTransform，上传侧合成）
    uint32_t primitiveIndex;        // ★反查A行钥匙（票据携带A行号前的寻址枢纽）
};

// ObjectStorePage单缓冲双账本页已拆（12-12拆分刀）：B=primitiveInstanceBuffers/GLSL PRIMITIVE_INSTANCES.instances、
// A=primitiveBuffers/GLSL COMPONENTS.components——A/B容量与生命周期解耦+runtime化前置

struct VertexInfo
{
    uint32_t positionID;
    uint32_t normalID;
    uint32_t tangentID;
    uint32_t texCoordID;
    uint32_t colorID;
    uint32_t boneIndexID;              
    uint32_t boneWeightID;
    uint32_t _padding;
    
};

struct MaterialInfo 
{
    //固定槽位///////////////////////////////
    float roughness;
    float metallic;
    float alphaClip;
    uint32_t useVertexColor;    //是否启用顶点颜色

    Vec4 baseColor;    // 材质常量色因子（词表：baseColor=常量，albedo=baseColor×贴图，diffuse=albedo×(1-m)）
    Vec4 emission;

    uint32_t textureDiffuse;
    uint32_t textureNormal;
    uint32_t textureArm;        //AO/Roughness/Metallic
    uint32_t textureSpecular;

    Vec2 textureOffset;
    Vec2 textureScale;

    //预留的通用槽位///////////////////////////////
    std::array<int32_t, 8> ints;
    std::array<float, 8> floats;
    std::array<Vec4, 8> colors;

    // 额外的纹理使用的下标，一共支持每材质
    std::array<uint32_t, 8> texture2D;      // 8个2d纹理
    std::array<uint32_t, 4> textureCube;    // 4个cube纹理
    std::array<uint32_t, 4> texture3D;      // 4个3d纹理

    float ior = 1.0f;                       // 折射率（薄透明层用，经G-Buffer IOR纹理(R8, (η-1)/2)中转给透射）；虹彩时兼作薄膜η2
    uint32_t iridescence = 0;               // 虹彩标志（经G-Buffer法线纹理.a中转为specF，光照端用烘焙F0跳过Schlick）
    float index2 = 1.0f;                    // 虹彩基底折射率η3（G-Buffer写入端烘焙时消费，不进G-Buffer）
    float dinc = 0.0f;                      // 虹彩膜厚标度（OPD=dinc·cosθ2，2η2已折叠，Range约0-6，非物理nm）
};

static_assert(sizeof(MaterialInfo) == 352, "MaterialInfo stride must match GLSL std430 ArrayStride 352 (see gbuffer.frag.spv)"); // TEMP DEBUG

struct DirectionalLightInfo
{
    Vec3 dir;
    float _padding0;
    Vec3 color;
    float intencity;
    float fogScattering;
    uint32_t castShadow;
    uint32_t lightID = 0;     
};

struct PointLightInfo
{
    Vec3 pos;
    float _padding0;
    Vec3 color;
    float intencity;
    float far;
    float fogScattering;
    uint32_t castShadow;
    uint32_t lightID = 0;      
};

struct DDGISetting
{
    Vec3  gridStartPosition;
    float _padding0;
    Vec3  gridStep;
    float _padding1;
    IVec3 probeCounts;
    float _padding2;

    float depthSharpness;
    float blendWeight;
    float normalBias;
    float energyPreservation;

    uint32_t irradianceTextureWidth;
    uint32_t irradianceTextureHeight;
    uint32_t depthTextureWidth;
    uint32_t depthTextureHeight;

    float maxProbeDistance;
    int   raysPerProbe;
    float _padding3[2];

    union { uint32_t _p0; bool enable; };   //cpp是一字节，glsl是四字节，手动对齐
    union { uint32_t _p1; bool visibilityTest; };
    union { uint32_t _p2; bool infiniteBounce; };
    union { uint32_t _p3; bool randomOrientation; };

    BoundingBox boundingBox;    //包围盒，世界空间

};

struct VolumeLightInfo
{
    DDGISetting setting;
};

struct LightSetting
{
    uint32_t directionalLightCnt = 0;
    uint32_t pointLightCnt = 0;

    uint32_t lightListVersion = 0;                                      // 活跃点光持久ID序列的FNV哈希；起折入D+A布局（D变则槽号全体平移，哈希必须跟变）
    uint32_t prevLightListVersion = 0;                                  // 上一渲染帧的哈希（ReSTIR时域守卫：不等=灯集/序/布局变过，旧采样作废）
    uint32_t areaLightCnt = 0;                                          // 面光块宽（预留恒0，arena [D+L, D+L+A)）
    uint32_t sunSlot = 0xFFFFFFFFu;                                     // 太阳槽号（D>0→0，无太阳→0xFFFFFFFF；2b阶段③消费）
    uint32_t _padding[2];
};

struct LightInfoGPU
{
    Vec4 position_range;   // .xyz=位置(方向光=预留) .w=range
    Vec4 radiance_type;    // .rgb=颜色×强度(预乘) .w=位域float{bit0-7类型,bit8=castShadow}
    Vec4 mainDirection_id; // .xyz=主方向 .w=CPU池id(暂无GPU读者,跨帧守卫走lightListVersion)
    Vec4 geometry;         // per-type联合体：.x=tanHalfAngle(聚光) .y=fogScattering(点/聚/方向) .zw=面光预留
};

inline float LightFlagsF(uint32_t flags) { float f; memcpy(&f, &flags, sizeof(float)); return f; }

#define LIGHT_SLOT_OFFSET       (0)
#define LIGHT_SETTING_OFFSET    (LIGHT_SLOT_OFFSET + MAX_LIGHT_COUNT * sizeof(LightInfoGPU))
#define LIGHT_OFFSET_MAX        (LIGHT_SETTING_OFFSET + sizeof(LightSetting))

struct LightInfo
{
    LightInfoGPU slot[MAX_LIGHT_COUNT];    
    LightSetting lightSetting;
};

// 与GPU侧set1 b26的volume_light_settings声明严格同构
struct VolumeLightSettingsHeader
{
    uint32_t volumeLightCnt = 0;
    uint32_t _padding[3];
    uint32_t volumeLightIDs[MAX_VOLUME_LIGHT_COUNT] = { 0 };
};

struct VolumeLightSettingsInfo
{
    VolumeLightSettingsHeader header;
    VolumeLightInfo volumeLights[MAX_VOLUME_LIGHT_COUNT];
};

struct LightIndex
{
    uint32_t index;             //光源索引信息，索引LightInfo内的实际光源信息  

};

struct GizmoBoxInfo 
{
    Vec3 center;
    float _padding0;
    Vec3 extent;
    float _padding1;
    Vec4 color;

};

struct GizmoSphereInfo 
{
    Vec3 center;
    float radious;
    Vec4 color;

};

// v2RT记录行=SBT record的payload体（与rchit的shaderRecordEXT块逐字段对齐）
// 收集制：RenderRayTraceManager按收集序append行段（摊平模型每Section一行），基行=段首行号写进instance的
// shaderBindingTableOffset；行0恒为哨兵（全0xFFFFFFFF，cluster过渡态legacy分流）。
// 行内容：模型级buffer对钥匙+Section的IB窗口起点（修primitiveID=Section局部号bug：全局三角=firstIndex+prim*3）+段材质
struct RTRecordRow
{
    uint32_t vertexID;              //模型级VB钥匙（VertexStream表下标）
    uint32_t indexID;               //模型级IB钥匙（bindless INDICES下标）
    uint32_t firstIndex;            //Section在模型合并IB内的起始索引
    uint32_t materialID;            //段材质（GPU材质池下标；收集时按组件材质解析）
};
static_assert(sizeof(RTRecordRow) == 16, "RTRecordRow must match rchit shaderRecordEXT block layout");

// 行0=首个真实记录行；recordRowBuffer保持0xFF初始化=
//   未写行防御，ray_query侧FF路由到防御性miss）

struct GizmoLineInfo
{
    Vec3 from;
    float _padding0;
    Vec3 to;
    float _padding1;
    Vec4 color;
};

struct GizmoBillboardInfo 
{
    Vec3 center;
    uint32_t textureID;
    Vec2 extent;
    Vec2 _padding;
    Vec4 color;
};

struct GizmoDrawData    // 间接绘制Gizmo信息
{ 
    RHIIndexedIndirectCommand command[4];
    GizmoBoxInfo boxes[MAX_GIZMO_PRIMITIVE_COUNT];
    GizmoSphereInfo spheres[MAX_GIZMO_PRIMITIVE_COUNT];
    GizmoLineInfo lines[MAX_GIZMO_PRIMITIVE_COUNT];
    GizmoBillboardInfo worldBillboards[MAX_GIZMO_PRIMITIVE_COUNT];

};

struct MeshClusterInfo
{
    uint32_t vertexID;		// 到实际的顶点buffer索引     
    uint32_t indexID;
    uint32_t indexOffset;   // 在对应indexBuffer里的起始偏移（每个cluster的index数目保持一致）
    float lodError;

    BoundingSphere sphere;

};

// typedef struct AnimatedTransformInfo 
// {
//     Mat4 transform[200];

// } AnimatedTransformInfo;


//Mesh Dgc Draw（★12-15词表刀：Indirect→Dgc——DGC间接绘制域类型族根）///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
struct MeshDgcMeta
{
    uint32_t _reserved[7];                  // ★12-14扩充池：原processSize/drawSize/frustumCull/occlusionCull刀4遗物收编
                                            //   （GPU零写者，"由GPU端计算写入"系谎话注释）；后续rejected/ticketsIn等统计逐位
                                            //   领用，两侧同构；字节偏移与旧布局逐位相同=零功能漂移
    uint32_t execCount = 0;                 // GPU原子可见行数（emit_draw.comp逐Section累加；Execute的sequenceCount源=
                                            //   MeshPass.cpp offsetof此字段；CPU commit期清零；offset 28冻结约定）

};

// 行组
// case A段64B行=文法token布局（驱动消费；GLSL侧MeshDrawRow同构）——
// [EXECUTION_SET@0(4B)][PUSH_CONSTANT@4(16B钥匙)][INDEX_BUFFER@24(官方VkBindIndexBufferIndirectCommandEXT
// =地址8B+size(u32)4B+indexType(u32)4B=16B流消费)][INDIRECT_INDEXED_DRAW@40(20B)]。
// 写者=GPU culling（可见物体展开；instanceCount播种1）——CPU不再写行。
// （INDEX_BUFFER token流消费=地址+size(u32)+indexType三字段——裸地址时代驱动把后8B当
// {size,indexType}读→绑定范围截断→越界取索引→健壮性丢弃→零像素；size高半槽=0被当
// UINT16→16位步长取索引→三角形全乱）
struct MeshDgcDrawRow
{
    uint32_t pipelineIndex;     // @0  执行集下标
    uint32_t pushVertexID;      // @4  push钥匙：VERTICES槽（PUSH_CONSTANT updateRange{VERTEX,0,16}）
    uint32_t pushIndexID;       // @8  INDICES槽
    uint32_t pushPrimitiveInstanceID;   // @12 B行号（PrimitiveInstance账本钥匙）
    uint32_t pushPad;           // @16 push块第4槽（恒0，对齐16B）
    uint32_t pushPad2;          // @20 pad——ibAddress 8对齐（device address读取口径）
    uint32_t ibAddressLo;       // @24 模型合并IB设备地址（lo）
    uint32_t ibAddressHi;       // @28（hi）
    uint32_t ibSize;            // @32 绑定范围字节（整IB=旧路径WHOLE同款，覆盖firstIndex取数窗口；
                                //     官方VkBindIndexBufferIndirectCommandEXT=addr8+size(u32)4+indexType4=16B）
    uint32_t ibIndexType;       // @36 VkIndexType载荷（=1=UINT32；旧版此处误放size高半=0
                                //     →驱动按UINT16步长取索引→三角形全乱=有像素但完全错误绘制）
    uint32_t indexCount;        // @40 Section三角形数×3
    uint32_t instanceCount;     // @44 CPU播种1，剔除单向归零（旧命令同款）
    uint32_t firstIndex;        // @48 Section在模型合并IB内的窗口
    uint32_t vertexOffset;      // @52 恒0（顶点拉取）
    uint32_t firstInstance;     // @56 材质id载荷（shader白嫖gl_InstanceIndex）
    uint32_t tailPad;           // @60 pad到64B（保各行ibAddress恒8对齐）
};

struct MeshDgcDrawStream
{
    MeshDgcDrawRow rows[MAX_PER_FRAME_PRIMITIVE_INSTANCE_SIZE];
};


//Cluster Dgc Draw（★12-15词表刀：Indirect→Dgc）///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// count=原始计数（traversal原子累加，可超档——诊断/看门狗源）；
// execCount=capped计数（=min(count,MAX_DGC_SEQUENCE_CAP)，Execute的sequenceCount源，offset 4；
// 16B对齐，GLSL侧CLUSTER_DGC_META块内联同构；12-13类型名统一刀去Batch=成员词根Meta同构）
struct ClusterDgcMeta
{
    uint32_t count;
    uint32_t execCount;
    uint32_t pad[2];
};

// NaniteCutRegRange已随RT票据化刀退役（12-16）：注册流/cutRegRanges表（b128）双亡——卡映射收拢
// A行rtCard字段（一次性事实非每帧流），票据源=C层RT视图票据窗（RT_CULL_VIEW_ID）

// ===== 帧首剔除链刀2：配方表条目（桶号=表2下标）=====
// 传统合成CS：票据×表1→桶→本配方→64B行全字段；nanite合成：桶→materialID（IB域零值——簇拉取顶点，簇管线走pass常量）
// 填写者=循环2（每帧重建自愈）；静态性=资产段结构（v1材质静态→内容恒定）
// push钥匙三件{vertexID,indexID,primitiveInstanceID}：前两件住本配方（bindless取数），primitiveInstanceID=票据现场
struct BinRecipe
{
    uint32_t execSet;               // 管线索引（pass管线池下标；刀5：nanite配方=簇管线执行集——traversal行@0直取）
    uint32_t materialID;            // 材质池下标（两侧共用→firstInstance载荷/旁表）
    uint32_t vertexID;              // push钥匙：VERTICES槽（bindless顶点取数）
    uint32_t indexID;               // push钥匙：INDICES槽
    uint64_t ibAddr;                // ┐传统配方（资产IB缓冲设备地址；nanite条目
    uint32_t ibSize;                // │ 全零——未来fallback段填粗模IB，字段天然预留）
    uint32_t indexType;             // │ 1=VK_INDEX_TYPE_UINT32
    uint32_t indexCount;            // │
    uint32_t firstIndex;            // │
    uint32_t vertexOffset;          // ┘ 恒0（现行口径）
    uint32_t _padding[1];           // 44+4=48B（structured buffer stride对齐）
};
static_assert(sizeof(BinRecipe) == 48, "BinRecipe必须48B——GLSL侧stride同构");


struct PrimitiveCullEntry
{
    uint32_t primitiveID;   // A行号（C读A行实例区间+资产局部球）
    uint32_t flags;         // bit0=forceVisible（sky域恒可见绕视锥/遮挡测试；设计=新实例默认可见v1无特例）
};
static_assert(sizeof(PrimitiveCullEntry) == 8, "PrimitiveCullEntry必须8B——GLSL侧stride同构");

// 元数据头（CPU每帧清零+烙count；计数器域=期2视图化per-view数组——GPU原子按viewId累加，回读=上帧统计）
struct PrimitiveCullMeta
{
    uint32_t primitiveCount = 0;            // 本帧参测primitive数（=派发工作组数；视图不变）
    uint32_t primitiveInstanceCount = 0;    // ΣnumInstances（CPU侧对账基线；视图不变）
    uint32_t ticketCount[MAX_VIEWS_PER_FRAME] = {};     // per-view：GPU原子可见票据数（CPU帧首清零）
    uint32_t frustumFail[MAX_VIEWS_PER_FRAME] = {};     // per-view：视锥拒绝数（forceVisible不计）
    uint32_t occlusionFail[MAX_VIEWS_PER_FRAME] = {};   // per-view：遮挡拒绝数（forceVisible不计）
};
static_assert(sizeof(PrimitiveCullMeta) == 8 + 12 * MAX_VIEWS_PER_FRAME, "PrimitiveCullMeta必须1544B——GLSL侧同构");

// ===== ★期2多视图：剔除视图注册表行（UE FPackedView职责子集——视锥/相机基础/LOD刻度/票据窗）=====
// 消费者=C实例剔除+簇级走树（视锥/遮挡/LOD测试输入，替换CAMERA硬编码=单视图退化形退役）+票据窗分址。
// UE对照：FPackedView矩阵载荷（NaniteShared.h:59）+全管线一个HZB+阴影视图HZB=nullptr纯视锥
// （InstanceCullingContext.h:102/ShadowSetup.cpp:2695）+SetCullingViewOverrides（LOD判据借主视图）；
// 我们直带Frustum六平面（intersection.glsl FrustumIntersectSphere直喂）+lodScale CPU烙定
struct ViewDataRow
{
    Frustum frustum;        // 96B 六平面（CameraInfo.frustum直拷；GLSL vec4 planes[6]同构）
    Mat4 view;              // 64B（OcclusionCull直喂）
    Mat4 proj;              // 64B（OcclusionCull直喂）
    Vec4 pos;               // xyz=eye（簇LOD ProjectedEdgeScaleMin+遮挡测试）
    Vec4 front;             // xyz=forward（ProjectedEdgeScaleMin视距轴）
    float near;
    float lodScale;         // 0.5×|proj[1][1]|×屏高/maxPixelsPerEdge（CPU烙定；阴影视图拷主视图=UE SetCullingViewOverrides同款）
    uint32_t ticketBase;    // 票据窗基址（本视图票据段在CULL_TICKETS的下标基；主视图=0）
    uint32_t ticketCap;     // 票据窗容量（饱和门=slot<cap尾部丢弃；主视图=B账本容量，阴影=TICKETS_PER_VIEW_SHADOW）
    uint32_t flags;         // bit0=hasHZB（阴影=0→跳遮挡测试纯视锥）
    uint32_t hzbIndex;      // DEPTH_PYRAMID元素（主视图=1；atlas路由预留，shader现恒读[1]）
};
static_assert(sizeof(ViewDataRow) == 288, "ViewDataRow必须288B——GLSL侧同构（域和280B尾补至16对齐=std430 array stride 288一致）");

struct ViewRegistryBlock { ViewDataRow rows[MAX_VIEWS_PER_FRAME]; };

// 票据窗分址（CPU烙行用；shader从行读base/cap=单一事实源）：视图0=主视图全额档，1..=阴影档
constexpr uint32_t ViewTicketBase(uint32_t viewId)  { return viewId == 0 ? 0 : MAX_PER_FRAME_PRIMITIVE_INSTANCE_SIZE + (viewId - 1) * TICKETS_PER_VIEW_SHADOW; }
constexpr uint32_t ViewTicketCap(uint32_t viewId)   { return viewId == 0 ? MAX_PER_FRAME_PRIMITIVE_INSTANCE_SIZE : TICKETS_PER_VIEW_SHADOW; }

// 紧凑票据=剔除唯一产出（下游合成/走树派发的行钥匙；无序=atomicAdd发射序不定，消费侧无序消费）
struct CullTicket { uint32_t primitiveInstanceID; uint32_t primitiveID; };
static_assert(sizeof(CullTicket) == 8, "CullTicket必须8B——GLSL侧同构");

// 票据流（GPU-only固定容量=★期2视图分段：主视图区[0,B账本容量)+127阴影区[base,cap)；
// 分址函数=ViewTicketBase/ViewTicketCap（行内烙定）；饱和门在shader侧slot<view.ticketCap）
struct CullTicketStream { CullTicket tickets[TICKET_STREAM_TOTAL]; };

// ★RT票据化刀：RT视图=注册表行1（RT_CULL_VIEW_ID）——RT域接C层视图消费者（UE 5.8.4对照：
// RT可见性位图独立于视锥SceneVisibility.cpp:912-917+culling mode默认Disabled
// RayTracingInstanceCulling.cpp:22-30=全量保守即UE默认态）；双disable旗住行flags bit2/bit3=行自描述
constexpr uint32_t RT_CULL_VIEW_ID = 1;

// ===== 帧首剔除链刀5：nanite资产表行（RNM上传期烙死恒定；行号=A行.naniteResourceEntry真值）=====
// roots=全局节点下标（走树种子；每根=每段，无跨段run）——b109瞬态名单的持久接替者
struct NaniteAssetGpuRow
{
    uint32_t rootCount = 0;                                 // 段根数（=sectionCount）
    uint32_t roots[MAX_SECTION_COUNT_PER_COMPONENT] = {};   // 全局节点下标；未用槽=0
};
static_assert(sizeof(NaniteAssetGpuRow) == 4 + 4 * MAX_SECTION_COUNT_PER_COMPONENT, "NaniteAssetGpuRow必须68B——GLSL侧stride同构");


// 行组
// 簇段stream行域（traversal写；单Execute覆盖全槽行域；行自描述=侧表12-13退役后钥匙住行内）
// 行=32B，对齐文法token偏移：字节0=EXECUTION_SET(执行集下标) 字节4=材质id（★自由格，gen不读）；
// 字节8起=VkDrawIndirectCommand{vertexCount@8,instanceCount@12,firstVertex@16,firstInstance@20}；
// 字节24=B行号primitiveInstanceID（★自由格） 字节28=clusterID packed{page:16,clusterInPage:16}（★自由格）
// firstInstance@20=rowSlot=vert自索引下标（b13只读视图pair[2*rowSlot+0/1]寻址）——合同降级：
// 侧表时代它是跨表查询钥匙，如今仅行内寻址。
// ★自由格纪律：gen文法只声明@0/@8-24五个token，@4/@24/@28驱动不碰——勿按[DRAW@0]惯性摆字段
//（12-03哑火案=off-by-4前科；改动三格前先核CLUSTER_DGC_TOKENS）
// （token偏移决定字段绝对字节，勿按[DRAW@0]惯性摆）
struct ClusterDgcDrawRow
{
    uint32_t data[8];
};

struct ClusterDgcDrawStream
{
    ClusterDgcDrawRow row[MAX_PER_FRAME_CLUSTER_SIZE];   // 全局行域（compaction紧凑槽[0,count)）
};














