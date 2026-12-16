#pragma once
#include "Core/Util/IndexAlloctor.h"
#include "Function/Global/Definations.h"
#include "Function/Render/RenderResource/Model.h"        // v2DrawBatch携带ModelRef（摊平路径）
#include "RenderPass.h"
#include "Function/Render/RenderResource/PipelineCache.h"
#include <array>
#include <cstdint>
#include <map>
#include <unordered_map>
#include <vector>

// mesh pass提供了对于各个需要光栅化绘制mesh的pass的抽象
// 围绕mesh pass需要提供场景图元收集，管线状态管理，合批，剔除，以及各个mesh pass的绘制代码生成的全部功能

// UE的图元收集过程 ///////////////////////////////////////////////////////////////////////////////////
// 每个FSceneRenderer创建一个FMeshElementCollector负责收集所有view的所有待绘制的meshbatch
// 每个view会有多个meshpass，
// 每个meshpass对应一个FMeshPassProcessor负责把当前pass需要绘制的meshbatch转化为meshdrawcommand
// 收集meshbatch会调用meshcomponent的动态添加函数（也有静态的，用不同的流程处理）
// 绘制命令的排序，合并等发生在创建meshdrawcommand后
// 最终会调用FMeshDrawCommand::SubmitDraw将FMeshDrawCommand转换为RHICmdList中的状态绑定和drawcall指令

// 最终设计方案///////////////////////////////////////////////////////////////////
// 1. GPU-Driven两维正交
// case A：EmitDrawPass按模型区间把组命令的instanceCount归零（每帧CPU重播种1，单向归零，无复位pass）
// nanite：ClusterCullPass树遍历+两级LOD+视锥，选中簇atomicAdd进本组预算条instanceCount并写可见簇清单
//         （簇实例名单={行号:24,簇命令号:8}由各槽Process期CPU烙定——槽过滤与区间路由都在名单，GPU零查表）
// 每个nanite管线组一条预算条（vertexCount=384恒定，firstInstance=此前nanite组簇数前缀和）；
// vis槽（GBuffer重载）=单区间0，材质解析延迟到resolve

// 2. Mesh pass
// 暂时没有单独抽象MeshElementCollector，直接在render system里完成对全部绘制的收集
// 目前仅有MeshRendererComponent一种组件提供了提交DrawBatch信息的CollectDrawBatch()函数，后续可以此为接口做扩展
// 单次绘制以DrawBatch结构体为基础，经过各个mesh pass提供的MeshPassProcessor子类完成指令解析和合批过程，并完成用于GPU端剔除和指令生成的全部数据收集
// 暂时没有CPU端剔除，后续可以做八叉树场景管理等提前削掉一部分
// MeshPassProcessor子类可重构部分处理流程函数来自定义处理，例如DrawBatch的收集条件，管线创建等过程
// 其余的功能已经尽可能封装，在扩展Mesh pass时只需要定义好processor的处理过程然后在渲染pass里靠processor录制绘制指令即可
// case A剔除需要配合EmitDrawPass，该pass会收集全部剔除处理的数据并进行计算

// 支持的全部渲染类型/////////////////////////////////////////////
// 1. case A（无nanite），	支持动画,		实例化，			支持前向&延迟，支持动态管线状态（摊平=万能前端，LoadFromFile恒跑Flatten）
// 2. nanite（virtual mesh），仅静态网格，	摆放级实例，	支持前向&延迟；全槽traversal直写（行自描述：
//    簇行32B自由格@4/@24/@28携三钥匙，12-13侧表退役刀；旧vis+resolve两段制/软光栅vis路线均退役）

// GPU端的数据索引顺序 ///////////////////////////////////////////////////////////////////////////////////////
//
//					┌----------> RHIIndexedIndirectCommand（firstInstance=材质id载荷，白嫖gl_InstanceIndex）
//	 [gl_instaceIndex] -----> ObjectInfo ----┬--> AnimatedTransformInfo
//														  ∧			├--> MaterialInfo
//														  │			 ├--> VertexStream ---> pos/normal/color/texCoord/tangent ...
//			┌-------------------------------------------------┘	 		 ╘--> IndexBuffer
//		    │
//	簇行32B（execSet@0+DRAW@8+钥匙自由格@4/@24/@28）-> NanitePage（页自描述）+ B行(model矩阵)
//		    ∧
//    [预算条firstInstance + gl_InstanceIndex]（drawIndirectFirstInstance=VK_TRUE，命令基址白嫖进实例号）
//    （树遍历产出：ClusterCullPass走fanout4树+两级LOD测试后写入；可见簇的去处=簇实例名单条目{行号:24,cmd:8}）
//
//  对于物体实例的索引依赖gl_instaceIndex（含firstInstance白嫖——多预算条槽各组的清单写入位=绘制读取位）
//  对于index下标的索引依赖gl_VertexIndex以及计算偏移值

// 收集、剔除、创建管线(pass自己的或者材质的)、打包绘制命令、pass内进行绘制命令

// 段级批（12-13段级收集刀）：批=组件(A行)×材质段——判决/配方体系的段轴从消费端（循环2配方/
// traversal叶端cell查询/合成CS段遍历，全部同轴）延伸到收集端。材质覆盖解析前移到组件
// CollectDrawBatch（收集期出终值），循环2零解析直填配方；旧摆放级批（blendModes并集+
// componentMaterials表指针+MeshBatchElement镜像壳）一并退役
typedef struct MeshBatch
{
    uint32_t primitiveID = 0xFFFFFFFFu;                         // A行号（判决块钥匙，binTableOffset=f(primitiveID)）
    uint32_t primitiveInstanceID = 0;                           // B行号（实例身份；票据/矩阵钥匙）
    uint32_t sectionIndex = 0;                                  // 资产级段号（表1块段轴同编号空间=clusterSection/traversal叶端同轴）
    MaterialRef material;                                       // 段材质解析终值（资产段材质⊕组件覆盖表）
    MaterialRelevance relevance;                                // 段级相关性（=material->GetRelevance()；pass拒绝唯一依据）
    ModelRef flattenModel;                                      // 模型引用（段窗口=Section(sectionIndex)；IsNanite派生）

    MeshBatch() = default;

} MeshBatch;

typedef struct DrawPipelineState
{
    uint32_t renderQueue;                               

    RHIShaderRef vertexShader;
    RHIShaderRef geometryShader;
    RHIShaderRef fragmentShader;

    RasterizerCullMode cullMode;           
    RasterizerFillMode fillMode;  
    CompareFunction depthCompare; 
    bool depthTest;                                    
    bool depthWrite;                     
    
    bool meshRender;
    bool clusterRender;


    friend bool operator== (const DrawPipelineState& a, const DrawPipelineState& b)
	{
		return  a.renderQueue == b.renderQueue &&
				a.cullMode == b.cullMode &&
				a.fillMode == b.fillMode &&
				a.depthTest == b.depthTest &&
				a.depthWrite == b.depthWrite &&
				a.depthCompare == b.depthCompare &&
                a.meshRender == b.meshRender && 
                a.clusterRender == b.clusterRender &&
                a.vertexShader.get() == b.vertexShader.get() &&
				a.geometryShader.get() == b.geometryShader.get() &&
				a.fragmentShader.get() == b.fragmentShader.get();
	}

    bool operator< (const DrawPipelineState& other)const
    {
        return  (renderQueue != other.renderQueue) ?                    (renderQueue < other.renderQueue) : 
                (cullMode != other.cullMode) ?                          (cullMode < other.cullMode) : 
                (fillMode != other.fillMode) ?                          (fillMode < other.fillMode) : 
                (depthTest != other.depthTest) ?                        (depthTest < other.depthTest) : 
                (depthWrite != other.depthWrite) ?                      (depthWrite < other.depthWrite) : 
                (depthCompare != other.depthCompare) ?                  (depthCompare < other.depthCompare) : 
                (meshRender != other.meshRender) ?                      (meshRender < other.meshRender) :
                (clusterRender != other.clusterRender) ?                (clusterRender < other.clusterRender) :
                (vertexShader.get() != other.vertexShader.get()) ?      (vertexShader.get() < other.vertexShader.get()) : 
                (geometryShader.get() != other.geometryShader.get()) ?  (geometryShader.get() < other.geometryShader.get()) : 
                (fragmentShader.get() != other.fragmentShader.get()) ?  (fragmentShader.get() < other.fragmentShader.get()) : false;
    }

} DrawPipelineState;

typedef struct DrawCommand
{
    RHIGraphicsPipelineRef pipeline;                 // DGC：initial管线（预绑保底，真管线=EXECUTION_SET逐行取）

    // ★12-13守卫归一刀：mesh/clusterCommandRange退役（恒{0,CAP}常量标签=冗余）——"该段dgc存在"
    // 判据=对应execution指针非空（发射侧Process同判据，两本账归一；pipeline非空被execution蕴含）
    RHIDgcExecutionRef meshDgcExecution;             // 本帧槽case A段执行器（文法/执行集/上限一揽子；非空=mesh命令）
    RHIBufferRef meshDgcStreamBuffer;           // mesh stream行域（64B行，按槽填）
    RHIBufferRef meshDgcMetaBuffer;             // mesh execCount载体=meshMetaBuffer（12-06自DATAS迁出；offset见Draw侧）
    RHIBufferRef meshDgcPreprocessBuffer;       // mesh汇编产物（执行器单块；命令存在⟹执行器已建=恒非null）

    RHIDgcExecutionRef clusterDgcExecution;          // 本帧槽簇段执行器（非空=cluster命令；与mesh互斥=发射侧各填各的）
    RHIBufferRef clusterDgcStreamBuffer;        // stream行域（按槽填）
    RHIBufferRef clusterDgcMetaBuffer;          // 槽级元数据count/execCount（按槽填）
    RHIBufferRef clusterDgcPreprocessBuffer;    // 汇编产物（执行器单块；命令存在⟹执行器已建=恒非null）

} DrawCommand;

typedef struct MeshPassDgcBuffers
{
    // ★12-13成员名统一刀：两侧同角色同词根（mesh*/cluster*对称）——行域=StreamBuffer（类型
    // DrawStream词根名实相符）、计数头=MetaBuffer；旧名meshSetting/meshDrawCommand/clusterBatchMeta退役。
    // ★12-15词表刀（Indirect→Dgc）：类型族MeshDgc*，RDG节点名与shader块名同根随动
    // （MESH_DGC_META/CLUSTER_DGC_META等——旧"独立字符串契约"三分裂随刀收敛）

    // caseA剔除计数头（12-06自DATAS独立：setting.execCount=Execute的sequenceCount源+DGC gen读；
    // INDIRECT类型=PREPROCESS读的同步位；GPU合成原子写execCount——刀4写者=合成CS（票据展开））
    Buffer<MeshDgcMeta> meshMetaBuffer = Buffer<MeshDgcMeta>(RESOURCE_TYPE_RW_BUFFER | RESOURCE_TYPE_INDIRECT_BUFFER);

    // mesh段64B行域（GPU合成可见展开写——CPU不再写行；Execute逐行取）
    Buffer<MeshDgcDrawStream> meshStreamBuffer = Buffer<MeshDgcDrawStream>(RESOURCE_TYPE_RW_BUFFER | RESOURCE_TYPE_INDIRECT_BUFFER, MEMORY_USAGE_GPU_ONLY);

    // 槽级元数据（count原始/execCount capped；CPU帧首清零+烙基址；execCount被Execute读）——
    // 12-06统一typed（同meshMetaBuffer形状；INDIRECT=gen契约载体同步位）
    Buffer<ClusterDgcMeta> clusterMetaBuffer = Buffer<ClusterDgcMeta>(RESOURCE_TYPE_RW_BUFFER | RESOURCE_TYPE_INDIRECT_BUFFER);

    // 簇段stream（traversal按可见(簇×摆放)写32B行；
    // Execute按批区间+offset执行；CPU不上传）
    Buffer<ClusterDgcDrawStream> clusterStreamBuffer = Buffer<ClusterDgcDrawStream>(RESOURCE_TYPE_RW_BUFFER | RESOURCE_TYPE_INDIRECT_BUFFER, MEMORY_USAGE_GPU_ONLY);

} MeshPassDgcBuffers;

// 各个meshpass对应子类，收集各meshpass需要的绘制信息，生成绘制指令
class MeshPassProcessor
{
public:
    void Init();
    void Process(const std::vector<MeshBatch>& batches);
    void Draw(RHICommandListRef command);

    const std::shared_ptr<MeshPassDgcBuffers>& GetDgcBuffers();
    RHIDgcExecutionRef GetClusterDgcExecution();   // 本帧槽簇段执行器（traversal RDG import preprocess用；帧口径=GetDgcBuffers同款ThreadFrameIndex）
    RHIDgcExecutionRef GetMeshDgcExecution();      // 本帧槽case A段执行器（可null=本pass无桶；Execute段预绑锚——BindDescriptorSet的layout硬依赖当前管线）

    // 帧首剔除链刀4/5+12-12统一刀：循环2按列注册材质管线（配方execSet来源）——
    // buildPipelineState(material,clusterRender)→OnCreatePipeline（clusterRender=true基底=簇vert，
    // 子类已按状态分叉）→dgcPipelines去重编址→RegisterPipeline按flavor翻目标执行器（懒建）。
    // ★clusterRender=几何事实由调用方呈报（RMM的isNanite），不入账不持久——复合键
    // [(materialID<<1)|clusterRender]同材质双身份正确分账（旧双入口双地图=RegisterClusterPipeline退役）
    uint32_t RegisterMaterialPipeline(const MaterialRef& material, bool clusterRender);

protected:
    virtual void OnCollectBatch(const MeshBatch& batch);                                        // 收集语义由子类全权定义（重载自持过滤+AddBatch；基类空默认）
    virtual RHIGraphicsPipelineRef OnCreatePipeline(const DrawPipelineState& pipelineState);    // 由子类重载，负责根据管线状态创建管线
    // ★12-13对账刀：表2填写壳（虚——子类重写，重载处字面声明本pass栏号"我是谁"；Map两表+遍历
    // 收下的批+mask检查+cell定位）+FillRecipe父类骨架（非虚——配方内容四列零差异=永久语义）
    virtual void OnFillRecipe();
    void FillRecipe(BinRecipe& r, const MeshBatch& batch);

    virtual void RegisterPipeline(uint32_t pipelineIndex, RHIGraphicsPipelineRef pipeline, bool needMesh, bool needCluster);    // 按槽位注册：懒建段执行器+write-once写执行集；virtual=子类可定制注册行为
    void CommitDrawCommands(const std::shared_ptr<MeshPassDgcBuffers>& buffers);    // 逐帧槽落盘：两笔SetData（meshMeta/clusterMeta的execCount清零=GPU原子底座）

    DrawPipelineState buildPipelineState(const MaterialRef& material, bool clusterRender);       // 从材质解析出管线状态（子类可复用）

    void AddBatch(const MeshBatch& batch)                                                           { batches.emplace_back(batch); }
    void AddDrawCommand(const DrawCommand& drawCommand);   // 逐帧槽落账（buffer钥匙=本帧槽；★12-15 j退役：原逐j扇出消亡）

    // 需要提交给GPU缓冲的信息 ///////////////////////////////////////////////////
    uint32_t slotClusterBudgetTotal = 0;                        // ΣclusterSize（GPU写"行"数的收集侧理论上限）
    // 槽位分配一次永不改写（append-only=在飞帧安全）。文法/执行集/preprocess/
    // 预绑保底/write-once位图全迁入RHIDgcExecution（帧无关资源）——本处理器按帧槽各持一对实例，
    // 每实例恰一块preprocess；跨帧WAR隔离=每帧各一实例，同帧多槽共享=同队列FIFO序安全
    std::vector<RHIGraphicsPipelineRef> dgcPipelines;           // 合并账本（跨帧持久，append-only；下标=两段共用编号）
    std::array<RHIDgcExecutionRef, FRAMES_IN_FLIGHT> meshDgcExecutions;      // case A段执行器（懒建于该帧首个case A桶）
    std::array<RHIDgcExecutionRef, FRAMES_IN_FLIGHT> clusterDgcExecutions;   // 簇段执行器（懒建于循环2首个nanite簇管线注册）
    std::unordered_map<uint64_t, uint32_t> materialPipelineMap; // 刀4+12-12统一刀：(materialID<<1)|clusterRender→执行集下标（持久=append-only账本族；复合键=同材质双身份分账）

    // GPU缓冲 ///////////////////////////////////////////////////
    // ★12-15 j维退役：dgcBuffers单例化——passCount("同C产出×N产出")经用户裁定无活客户
    // （多灯/split-screen/多PSO材质的乘法轴全归视图行/流内多行；死预留编码错误语义=拆除）。
    // 每帧都完全重构的buffer，因此每帧一份
    std::array<std::shared_ptr<MeshPassDgcBuffers>, FRAMES_IN_FLIGHT> dgcBuffers;
protected:
    // CPU端的数据处理结果 ///////////////////////////////////////////////////
    std::vector<MeshBatch> batches;                         // 本pass收下的批（OnFillRecipe壳遍历集——12-13对账刀protected=子类壳可及）
    std::array<std::vector<DrawCommand>, FRAMES_IN_FLIGHT> drawCommands;                        // CPU端的绘制指令也可能延迟执行，数据也需要每帧一份
};
typedef std::shared_ptr<MeshPassProcessor> MeshPassProcessorRef;

class MeshPass : public RenderPass
{
public:
    virtual void Init() override                                        { meshPassProcessor->Init(); }
    virtual MeshPassProcessorRef GetMeshPassProcessor()                 { return meshPassProcessor; }

protected:
    MeshPassProcessorRef meshPassProcessor = std::make_shared<MeshPassProcessor>();
};

