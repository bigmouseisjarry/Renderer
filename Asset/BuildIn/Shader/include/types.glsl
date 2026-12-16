#ifndef TYPES_GLSL
#define TYPES_GLSL
#include "defines.glsl"
struct RHIIndexedIndirectCommand 
{
    uint indexCount;
    uint instanceCount;
    uint firstIndex;
    int vertexOffset;
    uint firstInstance;
};

struct RHIIndirectCommand 
{
    uint vertexCount;
    uint instanceCount;
    uint firstVertex;
    uint firstInstance;
};

struct GlobalIconInfo           //图标的bindless索引
{
    // uint documentationIcon;
    // uint worldIcon;
    // uint entityIcon;
    uint cameraIcon;
    uint directionalLightIcon;
    uint pointLightIcon;
    // uint spotLightIcon;
    // uint skyLightIcon;
    // uint materialIcon;
    // uint textIcon;
    // uint decalIcon;
    // uint postProcessVolumeIcon;
    // uint exponentialHeightFogIcon;
    // uint volumetricCloudIcon;
    // uint atmosphericFogIcon;
    // uint skyAtmosphereIcon;

};

// v2RT记录行=SBT record的payload体（与C++ RTRecordRow逐字段对齐，std430 stride 16B）。
// 行0=哨兵（全0xFFFFFFFF，cluster过渡态legacy分流）；query命中行号=rayQueryGetIntersection...
// ShaderBindingTableRecordOffsetEXT（白嫖基行）+GeometryIndexEXT
struct RTRecord
{
    uint vertexID;              //模型级VB钥匙（VertexStream表下标）
    uint indexID;               //模型级IB钥匙（bindless INDICES下标）
    uint firstIndex;            //Section在模型合并IB内的起始索引；全局三角=firstIndex+primitiveID*3
    uint materialID;            //段材质（GPU材质池下标；收集时按组件材质解析）
};

// ★A/B双层记账（12-09对齐UE GPUScene两级行）：PrimitiveInstanceRow=B行（objectID所指）
//   PrimitiveRow=A行（组件公摊+实例区间地址票+钥匙/票枢纽）；帧首剔除链刀1：B行瘦身（见CPU侧RenderStructs.h同注）
struct PrimitiveInstanceRow
{
    mat4 model;                 // 世界变换（=local×A.baseTransform）——唯一逐实例数据
    uint primitiveIndex;        // ★反查A行钥匙（票据携带A行号前的寻址枢纽）
    uint _padding[3];           // 凑齐16B（mat4 64B+uint4=68→stride 80）
};

struct PrimitiveRow
{
    mat4 baseTransform;         // 组件基准变换（实例world=local×此基准）
    mat4 prevBaseTransform;     // ★上帧基变换：prevWorld=此×B行model（替代B行prevModel）
                                // （overrideBase已随刀5退役：材质解析改道表1/表2两本账）
    uint animationID;           // 保留位（当前恒0零读者；动画回归时落A）
    uint instanceOffset;        // ★地址票：本组件B行区间基址
    uint numInstances;          // ★地址票：区间长度（ISM=N，普通组件=1）

    BoundingSphere sphere;      // 资产局部包围球（刀1语义改：逐实例球由C推导=此×world）
    BoundingBox box;            // 资产局部包围盒（同上语义；GPU读者已删）
    vec4 debugData;
    uint naniteResourceEntry;   // ★钥匙1：nanite资源入口（0xFFFFFFFF=传统组件=路由位）
    uint binTableOffset;        // ★表1票：判决块在RRM缓冲起点（刀2启用）
    uint meshPassMask;          // ★表1票：有效pass栏位掩码（快筛用）
    uint sectionCount;          // ★表1票：段数（传统遍历边界/nanite段根循环边界）
    uint rtCard;                // ★RT票据化刀：RT卡映射（0xFFFFFFFF=无RT表示=C层bit1过滤；NSDMI默认C++侧=INVALID）
};

// ===== 帧首剔除链刀3：C层票据三件（C++侧RenderStructs.h同构，sizeof静态断言对账）=====
struct PrimitiveCullEntry
{
    uint primitiveID;           // A行号（C读A行实例区间+资产局部球）
    uint flags;                 // bit0=forceVisible（sky域恒可见绕测）
};

struct PrimitiveCullMeta
{
    uint primitiveCount;        // 本帧活组件数（=派发工作组数；视图不变）
    uint primitiveInstanceCount;        // ΣnumInstances（CPU侧对账基线；视图不变）
    uint ticketCount[MAX_VIEWS_PER_FRAME];           // ★期2 per-view：GPU原子可见票据数（CPU帧首清零）
    uint frustumFail[MAX_VIEWS_PER_FRAME];           // ★期2 per-view：视锥拒绝数（forceVisible不计）
    uint occlusionFail[MAX_VIEWS_PER_FRAME];         // ★期2 per-view：遮挡拒绝数（forceVisible不计）
};

struct CullTicket
{
    uint primitiveInstanceID;            // B行号
    uint primitiveID;           // A行号
};

// ===== 帧首剔除链刀2：表2配方（C++侧BinRecipe 48B同构，static_assert对账）=====
struct BinRecipe
{
    uint execSet;               // 传统行执行集下标（刀4：循环2按列经处理器注册管线烙定）
    uint materialID;            // 材质池下标（两侧共用→firstInstance载荷/旁表）
    uint vertexID;              // push钥匙：VERTICES槽（bindless顶点取数）
    uint indexID;               // push钥匙：INDICES槽
    uvec2 ibAddr;               // 传统配方（资产IB设备地址u64=2×u32小端——uint64_t不进共享struct惯例，
                                //   RT_CUT/THIN_CAP同款；offset16天然8对齐=字节布局与C++ uint64_t一致）
    uint ibSize;                // 绑定范围字节（整IB）
    uint indexType;             // 1=VK_INDEX_TYPE_UINT32
    uint indexCount;            // 段三角形数×3
    uint firstIndex;            // 段在合并IB内的窗口
    uint vertexOffset;          // 恒0（现行口径）
    uint _padding;              // 44+4=48B
};

struct VertexStream
{
    uint positionID;
    uint normalID;
    uint tangentID;
    uint texCoordID;
    uint colorID;
    uint boneIndexID;              
    uint boneWeightID;
    uint _padding;
};

struct Material
{
    float roughness;
    float metallic;
    float alphaClip;
    uint useVertexColor;

    vec4 baseColor;
    vec4 emission;

    uint textureDiffuse;
    uint textureNormal;
    uint textureArm;        //AO/Roughness/Metallic
    uint textureSpecular;

    vec2 textureOffset;
    vec2 textureScale;

    int ints[8];       
    float floats[8];   

    vec4 colors[8];

    uint textureSlots2D[8];
    uint textureSlotsCube[4];
    uint textureSlots3D[4];

    float ior;                // 折射率（薄透明层），G-Buffer IOR纹理(R8, (η-1)/2) 中转给透射；虹彩时兼作薄膜η2
    uint iridescence;         // 虹彩标志，G-Buffer 法线纹理.a 中转为 specF（光照端用烘焙F0跳过Schlick）
    float index2;             // 虹彩基底折射率η3（G-Buffer写入端烘焙时消费，不进G-Buffer）
    float dinc;               // 虹彩膜厚标度（OPD=dinc·cosθ2，2η2已折叠，Range约0-6，非物理nm）
};

// 颜色在写入端预乘进rgb
struct LightStructGPU
{
    vec4 position_range;   // .xyz=位置(方向光段=预留) .w=range(衰减远端)
    vec4 radiance_type;    // .rgb=颜色×强度(预乘) .w=floatBitsToUint位域{bit0-7类型,bit8=castShadow}
    vec4 mainDirection_id; // .xyz=主方向(方向光=太阳向;聚光=锥轴) .w=CPU池id(暂无GPU读者,跨帧守卫走lightListVersion)
    vec4 geometry;         // per-type联合体：.x=tanHalfAngle(聚光) .y=fogScattering(点/聚/方向) .zw=面光预留
};

#define LIGHT_TYPE_DIRECTIONAL 0u
#define LIGHT_TYPE_POINT      1u
#define LIGHT_TYPE_SPOT       2u

uint LightType(LightStructGPU l)       { return floatBitsToUint(l.radiance_type.w) & 0xFFu; }
bool LightCastShadow(LightStructGPU l) { return (floatBitsToUint(l.radiance_type.w) & 0x100u) != 0u; }

struct DDGISetting
{
    vec3  gridStartPosition;
    vec3  gridStep;
    ivec3 probeCounts;
    float _padding2;

    float depthSharpness;
    float blendWeight;
    float normalBias;
    float energyPreservation;

    int irradianceTextureWidth;
    int irradianceTextureHeight;
    int depthTextureWidth;
    int depthTextureHeight;

    float maxProbeDistance;
    int   raysPerProbe;
    float _padding3[2];

    bool enable; 
    bool visibilityTest; 
    bool infiniteBounce;
    bool randomOrientation;

    BoundingBox boundingBox;   
};

struct VolumeLight
{
    DDGISetting setting;
};

struct LightSetting
{
    uint directionalLightCnt;
    uint pointLightCnt;

    uint lightListVersion;                           // 本帧活跃点光序列哈希（密集槽语义章；2a₂起折入D+A布局）
    uint prevLightListVersion;                       // 上一渲染帧哈希（ReSTIR时域守卫）
    uint areaLightCnt;                               // 面光块宽（预留恒0，[D+L, D+L+A)）
    uint sunSlot;                                    // 太阳槽号（D>0→0；无太阳→LIGHT_ID_INVALID；2b阶段③消费）
    uint _padding[2];
};

struct GizmoBoxInfo 
{
    vec3 center;
    float _padding0;
    vec3 extent;
    float _padding1;
    vec4 color;
};

struct GizmoSphereInfo 
{
    vec3 center;
    float radious;
    vec4 color;
};

struct GizmoLineInfo 
{
    vec3 from;
    float _padding0;
    vec3 to;
    float _padding1;
    vec4 color;
};

struct GizmoBillboardInfo 
{
    vec3 center;
    uint textureID;
    vec2 extent;
    vec2 _padding;
    vec4 color;
};

// MeshCardInfo已随Surface Cache整体退役

// SurfaceCacheData已随SC退役

struct MeshCluster
{
    uint vertexID;
    uint indexID;
    uint indexOffset;
    float lodError;

    BoundingSphere sphere;
};

struct MeshClusterGroup
{
    uint clusterID[CLUSTER_GROUP_SIZE];

    uint clusterSize;
    float parentLodError;
    uint mipLevel;
    float _padding;

    BoundingSphere sphere;
};

// MeshClusterDrawInfo侧表退役（12-13侧表退役刀：三钥匙搬进簇行32B自由格——
// @4=materialID/@24=primitiveInstanceID/@28=clusterID packed；vert经b13只读视图自索引行格）

struct MeshDgcMeta        // ★12-15词表刀：旧IndirectMeshMeta退役（Indirect根迁Dgc；12-13类型名统一刀：更旧IndirectSetting退役）
{
    uint _reserved[7];  // ★12-14扩充池：原processSize/drawSize/frustumCull/occlusionCull刀4遗物收编（GPU零写者）——与CPU侧同构
    uint execCount;     // GPU原子可见行数（emit_draw.comp逐Section累加；Execute的sequenceCount源；CPU commit期清零；offset 28冻结约定）
};

// IndirectMeshDrawInfo/IndirectClusterDrawInfo/IndirectClusterGroupDrawInfo退役
// （旧剔除输入台GLSL镜像，零读者；12-13清尸刀收编DrawInfo——展开链死，材质id由配方烙行）

// ===== 2d树遍历域：Nanite GPU结构（与C++ POD逐字段对齐；页=raw字节自描述，仅地址行偏移常量伴行） =====
#define NANITE_HIERARCHY_FANOUT 4
#define NANITE_HIERARCHY_SLOT_DISABLED 0u
#define NANITE_HIERARCHY_SLOT_LEAF 1u
#define NANITE_HIERARCHY_SLOT_INTERNAL 2u

// 树节点（144B=4槽；lodBounds/误差两档/childRef/numChildren/slotType——槽位语义见NaniteHierarchy.h）
struct NaniteHierarchyNode
{
    vec4 lodBounds[4];              // 槽位子树LODBounds并集球（xyz+radius，模型空间）
    float minLODError[4];           // 槽位子树最小簇lodError
    float maxParentLODError[4];     // 槽位子树最大parentLodError（停在此槽接受的误差上界）
    uint childRef[4];               // internal=全局节点下标 leaf=attached数组全局偏移（上传期已重定基）
    uint numChildren[4];            // leaf=组children簇数 internal=0
    uint slotType[4];               // 0=禁用 1=leaf 2=internal
};

// NaniteInstance已随刀5退役（b109瞬态名单死亡：traversal改吃C层票据+资产表——
// roots住NaniteAssetRow，材质走表2配方）

// ===== 帧首剔除链刀5：nanite资产表行（RNM上传期烙死恒定；行号=A行.naniteResourceEntry真值）=====
struct NaniteAssetRow
{
    uint rootCount;                                 // 段根数（每根=每段，无跨段run）
    uint roots[MAX_SECTION_COUNT_PER_COMPONENT];    // 全局节点下标（走树种子；未用槽=0）
};

struct ClipmapLevel
{
    vec3 center;
    float _padding1;

    int level;
    int extent;
    float voxelSize;
    float _padding2;
};

struct ClipmapInfo
{
    int totalMipLevel;
    int _padding[3];

    ClipmapLevel levels[32];    // 32级再怎么也应该够了
};

struct ClipmapRegion
{
    ivec3 min;
    int _padding1;
    ivec3 extent;
    int _padding2;

    int mipLevel;
};

struct ExposureSetting
{
    float minLog2Luminance;             //最小亮度，对数
    float inverseLuminanceRange;        //亮度范围，对数倒数
    float luminanceRange;               //亮度范围，对数
    float numPixels;                    //总像素数
    float timeCoeff;                    //时间加权
    float _padding[3];
};


// ReSTIR DI 被采样光源信息（https://zhuanlan.zhihu.com/p/703950102）
struct LightSample
{
    uint lightID;               // 光源索引
};

struct DIReservoir
{
    LightSample sampl;

    float pHat;                 // 当前光源的重要性采样权重（targetPdf）
    float sumWeights;           // 已处理的(pHat / proposalPdf)权重和
    float w;                    // SIR PDF的倒数
    uint numStreamSamples;      // 已处理的采样总数 M
};

// ReSTIR GI 命中样本
struct HitSample
{
    vec3 hitPos;
    float _padding0;
    vec3 hitNormal;
    float _padding1;
    vec3 outRadiance;
    float _padding2;
};

struct GIReservoir
{
    HitSample sampl;

    float lum;                   // 目标分布p̂=luminance(outRadiance)
    float sumWeights;           // 已处理的(lum / proposalPdf)权重和
    float _padding3;            // 补齐float（原contributionWeight退役：Ŵ≡sumWeights/(lum·M)消费点就地算；空域z修正的M/z折进sumWeights）
    uint numStreamSamples;      // 已处理的采样总数 M
};

struct RestirDISetting
{
    int initialSampleCount;

    int temporalSampleCountMultiplier;
    float temporalPosThreshold;

    float spatialPosThreshold;
    float spatialNormalThreshold;
    float spatialRadius;

    uint combineMode;
    uint visibilityReuse;
    uint temporalReuse;
    uint spatialReuse;
    uint unbias;
    uint bruteLighting;
    uint showWeight;
    uint showLightID;
};

struct RestirGISetting
{
    int initialSampleCount;

    int temporalSampleCountMultiplier;
    float temporalPosThreshold;

    float spatialPosThreshold;
    float spatialNormalThreshold;
    float spatialRadius;


    uint combineMode;
    uint visibilityReuse;
    uint temporalReuse;
    uint spatialReuse;
    uint unbias;
    uint enableSkybox;
    uint showRadiance;
    // 刀③退役：surfaceCacheFactor（cache查表路径）与hitShadingMode（A/B开关）——NEE为唯一形态
};

// SurfaceCacheLightingDispatch已随SC退役

// 表面着色参数全量结构体（对位HRP SurfaceInfo，20
// 一个结构体两级填充深度：光栅/deferred档由DecodeGBuffer(纹理)或GetSurfaceInfo(材质采集)填子集，
// RT档将来由材质直构路径填全量。命名按我们既有词汇：HRP.specular→F0 / HRP.smoothness→roughness反向 / HRP.index→ior。
struct SurfaceInfo
{
    vec3 diffuse;        // 已预乘(1-m)（我们约定：不乘HRP的0.96，镜面损失由光照期k_diffuse=(1-F)记账）
    float transparent;   // 透射率（1-albedo.a）
    vec3 F0;             // 镜面反射率（金属混合，或虹彩=写入期烘焙薄膜色）
    float roughness;     // 感知粗糙度直传（a2=Pow4(roughness)）
    vec3 normal;         // 着色法线（含法线贴图）
    vec3 tangent;        // 各向异性切向（预留，光栅档零填充）
    vec3 gnormal;        // 几何法线（RT偏移/AO方向gating用）
    vec3 emission;
    float ao;
    float aniso;         // 各向异性强度（预留，光栅档恒0）
    float specF;         // 烘焙F0跳Schlick标志（虹彩写入期烘焙时=1）
    float iridescence;   // 运行时薄膜求值标志（RT档预留；光栅档恒0——烘焙通道走specF）
    float ior;           // 折射率（兼薄膜η2；G-Buffer薄透明槽R8中转）
    float index2;        // 虹彩基底折射率η3（材质直构可得，G-Buffer不携带）
    float dinc;          // 虹彩膜厚标度（OPD=dinc·cosθ2，2η2已折叠，Range约0-6）
    float clearCoat;     // 清漆（预留，光栅档恒0）
    float sheen;         // 织物光泽（预留，光栅档恒0）
    float Ld;            // 次表面散射平均自由程（预留，配ImportanceSampleRd）
};
#endif
