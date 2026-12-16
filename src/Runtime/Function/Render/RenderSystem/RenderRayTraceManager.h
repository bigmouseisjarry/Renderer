#pragma once

#include "Function/Global/Definations.h"
#include "Function/Render/RHI/RHIResource.h"
#include "Function/Render/RenderResource/Buffer.h"    // DynamicBuffer（薄顶盖喂数九件+全局表）
#include "Function/Render/RenderResource/RenderStructs.h"
#include <array>
#include <mutex>
#include <vector>

class Model;    // RegisterNaniteRTAsset(Model*)声明用前向

// 光追域manager：TLAS生命周期+每帧instance收集。
// 构建本体在RDG的TLASUpdatePass（Write("TLAS Storage")+恒BUILD）；本类只持有资产与喂数据。
// set2迁移后本类对外零描述符职责——AS描述符随消费pass的set2边逐pass写
//
// v2RT记录表收集制——
//   · 收集实例时同步收集记录行（摊平模型每Section一行；纯光栅不收集=行段不存在，天然"记录不上GPU"）
//   · 基行=行段首行号（收集序产生），写进instance.shaderBindingTableOffset
//   · 行0恒为哨兵（cluster过渡态legacy分流，sbtOffset指向哨兵行）
//   · 行数据每帧tick散射进所有注册RT管线的SBT record payload（rchit经shaderRecordEXT直读）
//   · 管线注册制：需要ray pipeline的pass在Init创建管线后Register进来
class RenderRayTraceManager
{
public:
    void Init();
    void Tick();

    // nanite模型帧域注册——clasp自建已在Model侧，本函数只做全局表段/thin-cap carve/
    // 户口/喂数扩容（原BuildNaniteCLAS的帧域后半段；资产装配域已归位Model）。
    // 幂等（重入模型跳过）
    void RegisterNaniteRTAsset(Model* model);

    // ---- 刀3步2消费面（HasNaniteThinCaps零读者已随12-05账本统一刀退役）----
    // GetNaniteThinCapPoolCount/Address/Index——见cpp退役注释（PoolCount唯一消费者已改委托）
    // 薄顶盖批量build装配收拢（原TLASUpdatePass pass① lambda裸装配——字段全本类帧态，
    // 批量API形态=一命令组全部模型；★12-16语义归位刀：两槽位参数直取（slot=FIF槽/poolHalf=池半区
    // 乒乓位=tick bit1），tick换算归拥有它的调用方——原buildOrdinal序数传参跨边界只剩&1消费=语义越界）
    void RecordClusterBlasBuild(RHICommandListRef command, uint32_t slot, uint32_t poolHalf);
    uint32_t GetNaniteThinCapTotalClusters() const        { return thinCapTotalClusters; }
    uint32_t GetNaniteThinCapMaxPerAS() const             { return thinCapMaxPerAS; }
    RHIBufferRef GetNaniteThinCapRefBuffer(uint32_t slot)     { return thinCapRefBuffer[slot].GetBuffer(); }
    RHIBufferRef GetNaniteThinCapInfoBuffer(uint32_t slot)    { return thinCapInfoBuffer[slot].GetBuffer(); }
    RHIBufferRef GetNaniteThinCapDstBuffer(uint32_t slot)     { return thinCapDstBuffer[slot].GetBuffer(); }
    RHIBufferRef GetNaniteThinCapSizeBuffer(uint32_t slot)    { return thinCapSizeBuffer[slot].GetBuffer(); }
    RHIBufferRef GetNaniteThinCapScratch(uint32_t slot)       { return thinCapScratch[slot].GetBuffer(); }
    RHIBufferRef GetNaniteThinCapPoolBuffer()                 { return thinCapPoolBuffer; }   // 合并池（IMPLICIT arena宿主+TLAS pass import源+RT pass读边）
    static constexpr uint64_t ThinCapSlotBytes()              { return NANITE_THIN_CAP_SLOT_BYTES; }   // 槽半区字节数（双sub-arena步长=此值/2）

    // ---- build=IMPLICIT（驱动在池槽半区
    //      双sub-arena内自选子址+回写dstAddressBuffer/dstSizeBuffer）；地址回流=GPU链（TLASUpdatePass内
    //      patch CS读本槽回写表→覆写TLAS实例buffer引用字段），CPU零地址知识（GetNaniteThinCapAddress
    //      返回烙死占位，提交前必被覆写）
    RHIBufferRef GetNaniteThinCapModelRowBuffer(uint32_t slot) { return thinCapModelRowBuffer[slot].GetBuffer(); }   // 实例i→回写表行旁表（0xFFFFFFFF=非薄顶盖）
    RHIBufferRef GetCLASAddressTable()                        { return clasAddressTable.GetBuffer(); }
    RHIBufferRef GetCLASPageClusterBases()                    { return clasPageClusterBases.GetBuffer(); }
    RHIBufferRef GetThinCapRegionBases()                      { return thinCapRegionBases.GetBuffer(); }
    RHIBufferRef GetRTCutErrorBuffer(uint32_t slot)           { return cutErrorBuffer[slot].GetBuffer(); }

    // TLAS按帧槽持有（槽i恒BUILD到本槽storage；句柄永不变）。storage一律由tlas->GetStorageBuffer()
    // 自取（RDG一站式AccelerationStructure导入），无转发层
    RHITopLevelAccelerationStructureRef GetTLAS(uint32_t slot)            { return tlas[slot]; }

    // 本帧收集的instance数据（TLASUpdatePass在Build期取副本按值捕入Execute）
    const std::vector<RHIAccelerationStructureInstanceInfo>& GetInstances() const { return instances; }

    // ---- v2RT记录表 ----
    // SBT record铺设容量（manager变量，非shader宏；pass Init创建SBT时取）。★暂不支持扩容重建——
    // 超容=收集期WARN+截断（被截段照常渲染但RT命中落到0xFF哨兵=legacy退化），重建功能上线后换成分配
    uint32_t GetRTRecordCapacity() const                                  { return rtRecordCapacity; }
    void RegisterRayTracingPipeline(RHIRayTracingPipelineRef pipeline)    { rayTracingPipelines.push_back(pipeline); }

private:
    void PrepareRayTracePass();

    std::vector<RHIAccelerationStructureInstanceInfo> instances;
    std::array<RHITopLevelAccelerationStructureRef, FRAMES_IN_FLIGHT> tlas;

    std::vector<RHIRayTracingPipelineRef> rayTracingPipelines;    // 注册的RT管线（tick向它们的SBT payload喂数）
    std::vector<RTRecordRow> recordRows;                          // 收集行staging：[0]=哨兵恒驻，[1..]=摊平Section行
    RHIBufferRef recordRowBuffer;                                 // query形态读源（set1 b29；与SBT payload同源双投）
    uint32_t rtRecordCapacity = 4096;

    // ---- 刀D账本已统一（12-05）：RT半脸字段收编进RNM::NaniteAssetRecord（唯一账本），本类只剩
    //      RT域GPU表+帧槽喂数——卡操作经RNM API（RegisterRTCard/GetRTCardViews，自带账本锁）----
    DynamicBuffer<uint64_t> clasAddressTable;          // u64×全局簇数：{页簇基+簇号}→CLAS设备地址（grow-on-upload）
    DynamicBuffer<uint32_t> clasPageClusterBases;      // u32×全局页数：页→该页首簇全局簇下标（traversal packed引用解簇号）
    DynamicBuffer<uint32_t> thinCapRegionBases;        // u32×模型数：模型→引用区域基（traversal写定位）
    // ——RT切割静态装配料（★12-16票据化刀：cutDescriptorBuffer/cutRootBuffer/cutRootCursor三件退役——
    //    走树入口迁C层RT视图票据窗：卡映射=A行rtCard、根=NANITE_ASSET_TABLE资产行（同源同值）；
    //    墓碑语义=票据缺席（rtCard INVALID/组件死=零票据），rootCount健康度重写段随之消亡）——
    DynamicBuffer<uint32_t> cutErrorBuffer[FRAMES_IN_FLIGHT];   // u32×卡行：卡切割误差（每帧槽位化）
                                                       // error CS atomicMin写/walk CS原子交换=认领+自净——
                                                       // 槽N的写者链：注册期出生写全1→error(N)min→walk(N)交换+恢复全1
                                                       // →slot复用(N+2)时fence已过（modelRows旁表同款纪律）
    uint64_t clasTotalBytes = 0;            // 显存账（池累计）
    std::mutex clasMutex;                   // RT域全局表互斥（注册期append/重写 vs 帧读取；账本已迁RNM——卡操作经其API自带锁，本锁只护表）

    // ---- 薄顶盖合并池（步2）：单buffer两帧槽半区，固定容量一次性分配（AS内存不可拷贝搬迁=不可grow；
    //      溢出FATAL大声报——容量按当前场景60+模型余量，超限报错调常量）----
    static constexpr uint64_t NANITE_THIN_CAP_SLOT_BYTES = 32ull * 1024 * 1024;   // 单槽半区32MB
    RHIBufferRef thinCapPoolBuffer;         // 合并池（两帧槽半区；RESOURCE_TYPE_RAY_TRACING/AS_STORAGE用法）
    uint64_t thinCapPoolCursor = 0;         // 半区内已用游标（字节，模型追加单调）
    DynamicBuffer<uint32_t> thinCapModelRowBuffer[FRAMES_IN_FLIGHT];   // 实例→回写表行旁表（u32×实例，帧槽grow-on-upload）

    // ---- 每帧薄顶盖喂数（帧槽buffer；traversal唯一生产者，TLAS pass唯一消费者） ----
    DynamicBuffer<uint8_t> thinCapRefBuffer[FRAMES_IN_FLIGHT];       // uvec2×Σ簇引用（per-model区域，traversal原子append）
    DynamicBuffer<uint8_t> thinCapInfoBuffer[FRAMES_IN_FLIGHT];      // 16B×模型{count原子,stride=8,u64 ref区地址}（驱动BuildClustersBottomLevelInfoNV同构）
    DynamicBuffer<uint64_t> thinCapDstBuffer[FRAMES_IN_FLIGHT];      // u64×模型薄顶盖地址（加载期烙死）
    DynamicBuffer<uint32_t> thinCapSizeBuffer[FRAMES_IN_FLIGHT];     // u32×模型AS尺寸（加载期查询）
    DynamicBuffer<uint8_t> thinCapScratch[FRAMES_IN_FLIGHT];         // build scratch（尺寸=加载期按(Σ,max)查询）
    uint32_t thinCapTotalClusters = 0;      // opInput约束Σ（=globalClusterCount镜像）
    uint32_t thinCapMaxPerAS = 0;           // opInput约束max（最大模型簇数）
    uint32_t thinCapRegionCursor = 0;       // 引用区域分配器（uvec2条目，前缀和）

    void RewriteThinCapStatics();           // 喂数buffer grow/模型追加后重写全部静态字段（stride/refAddress/dst/size）
};
