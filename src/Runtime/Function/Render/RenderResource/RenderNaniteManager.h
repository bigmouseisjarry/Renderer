#pragma once

#include "Core/Mesh/VirtualMesh/NaniteHierarchy.h"
#include "Core/Mesh/VirtualMesh/NanitePage.h"
#include "Function/Render/RHI/RHIResource.h"
#include "Function/Render/RenderPass/RenderPass.h"    // MESH_PASS_TYPE_MAX_CNT（LUT域数）
#include "Function/Render/RenderResource/Buffer.h"    // DynamicBuffer（grow-on-upload喂数体）
#include "Function/Render/RenderResource/RenderStructs.h"   // NaniteAssetGpuRow（★刀5资产表行）

#include <mutex>
#include <vector>

class Model;
class Material;
typedef std::shared_ptr<Material> MaterialRef;

// Nanite域manager：
// 虚拟几何资产的统一收容所（**纯资产层**——实例行/覆盖域表已随12-05实例层归位刀迁RenderMeshManager，
// 本类只剩模型级：账本+页/树池+CLAS桥表）。架构位：
//   · 2d（本刀）：**全局单buffer三件套**（页/树节点/attached引用——{page:16,clusterInPage:16}全局打包
//     本就要求全局寻址；grow-on-upload：容量不足时重建翻倍+拷贝，加载期低频）
//   · CLAS两级组装的喂数（页内BDA直引）
class RenderNaniteManager
{
public:
    void Init();
    void Tick();

    // 页上传：模型加载期调用（重入=幂等跳过）。**全局页buffer追加**（页i落位全局pageBase+i）
    // 返回全局页基号（树叶引用打包用全局页号）
    uint32_t UploadNanitePages(Model* model, const std::vector<NanitePage>& pages);

    // 层级树上传（2c fanout4森林）：全局node/attached buffer追加+record记账（nodeBase/roots）
    void UploadNaniteHierarchy(Model* model, const std::vector<NaniteHierarchyNode>& nodes,
        const std::vector<uint32_t>& attachedRefs, const std::vector<uint32_t>& roots);

    void UnregisterNanite(Model* model);    // Model::~Model注销（EngineContext::Destroyed守卫）

    // 模型全局页基号（CLAS构建的clusterID={page:16,clusterInPage:16}打包用）。
    // 未注册返回0xFFFFFFFF（16-bit位宽锚下不可能的合法值）
    uint32_t GetModelPageBase(Model* model);

    // 资产层只读口（12-05实例层归位：RT切割注册期取行装配料nodeBase+roots；锁内拷贝roots）

    // ★刀5资产表行号查询（A行.naniteResourceEntry真值源）：行=账本数组下标（append-only+墓碑=行号稳定）。
    // 未注册（异步bake竞态窗）返回0xFFFFFFFF=A行INVALID→合成/traversal跳过，下帧自愈
    uint32_t GetNaniteAssetRow(Model* model);
    RHIBufferRef GetAssetTableBuffer()          { return assetTableBuffer.GetBuffer(); }

    // RT卡只读视图（消费面遍历口——锁内拷贝，卡本体不出门；writebackRow=缓冲行绝对号，消费面用字段不用循环下标）
    struct RTCardView
    {
        Model* model = nullptr;
        uint32_t writebackRow = 0;
        uint32_t refRegionBase = 0;
        // （rootCount已随12-16票据化刀退役：descriptor重写料亡——墓碑卡=票据缺席）
    };

    // ——RT半脸注册/查询（12-05账本统一刀：原RRTM::rtAssets/globalClusterCount收编，账本唯一）——
    // RTCard注册（RRTM注册执行器调用；幂等=已注册返回既有行；页/树半脸卡必须已存在=页上传先行）。
    // 返回writebackRow（=卡下标，显式字段化取代"下标即行号"契约）+按全局簇分配器分配的clusterBase
    bool RegisterRTCard(Model* model, uint32_t clusterCount, uint64_t poolBytes, uint32_t refRegionBase,
        uint32_t& writebackRow, uint32_t& clusterBase);
    bool IsRTCardRegistered(Model* model);                  // 幂等预查
    uint32_t GetRTCardCount();                              // 卡数（薄顶盖"模型数"=writebackRow域大小）
    uint32_t GetRTCardViews(std::vector<RTCardView>& out);  // 消费面遍历口（RewriteThinCapStatics等；返回数量）
    uint32_t GetGlobalClusterCount() const                  { return globalClusterCount; }

    RHIBufferRef GetGlobalPageBuffer() const        { return globalPageBuffer.GetBuffer(); }
    RHIBufferRef GetHierarchyNodeBuffer() const     { return hierarchyNodeBuffer.GetBuffer(); }
    RHIBufferRef GetHierarchyAttachedBuffer() const { return hierarchyAttachedBuffer.GetBuffer(); }
    uint32_t GetGlobalPageCount() const             { return globalPageCount; }

private:
    struct NaniteAssetRecord
    {
        Model* model = nullptr;
        uint32_t pageBase = 0;              // 全局页号区间[base, base+count)
        uint32_t pageCount = 0;
        uint32_t nodeBase = 0;              // 本模型树节点在全局node buffer的基址（下标）
        std::vector<uint32_t> roots;        // 本模型各Section根（模型内节点下标——全局= nodeBase+roots[s]）
        // ——RT半脸（12-05账本统一刀：原RRTM::NaniteRTAsset收编，两本账合一卡）——
        uint32_t clusterBase = 0;           // 本模型首簇的全局簇下标（地址表寻址基址；RT注册时分配）
        uint32_t clusterCount = 0;
        uint64_t poolBytes = 0;             // clasp池显存（显存账口径；宿主在clasp资源内保活）
        uint32_t refRegionBase = 0;         // 引用区域基（uvec2条目单位，全模型前缀和；REGION_BASES表同源）
        uint32_t writebackRow = 0xFFFFFFFFu; // ★dense卡行（刀a补丁）：RT注册序分配0..count-1，注册期定死永不变
                                             // （墓碑保行；原=账本数组下标——无clasp模型会造稀疏行，info/dst/size按
                                             //  dense数预留即OOB，dense分配器根治）
        bool rtRegistered = false;          // RT半脸已注册（writebackRow=卡下标，Deposit进Model）
    };

    std::vector<NaniteAssetRecord> naniteAssets;
    uint32_t globalPageCount = 0;           // 全局页号分配器（单调递增）
    uint32_t globalClusterCount = 0;        // 全局簇分配器（12-05账本统一刀自RRTM收编；追加基址）
    uint32_t rtCardCount = 0;               // ★dense卡行分配器（刀a补丁）：RT注册序0..count-1（墓碑保行不回收）
    uint32_t hierarchyNodeCount = 0;        // 全局节点计数（追加基址）
    uint32_t hierarchyAttachedCount = 0;    // 全局attached引用计数（追加基址）

    DynamicBuffer<uint8_t> globalPageBuffer;          // 页字节体（128KB×全局页数；STORAGE+BDA）
    DynamicBuffer<uint8_t> hierarchyNodeBuffer;       // 树节点数组（144B/节点）
    DynamicBuffer<uint8_t> hierarchyAttachedBuffer;   // attached簇引用数组（{page:16,clusterInPage:16}全局页号）
    DynamicBuffer<NaniteAssetGpuRow> assetTableBuffer;  // ★刀5资产表（{rootCount,roots[16]}×行；UploadNaniteHierarchy追加烙定——b109瞬态名单的持久接替者）
    std::mutex assetsMutex;                     // naniteAssets互斥
};
