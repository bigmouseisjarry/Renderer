#include "RenderNaniteManager.h"
#include "Function/Global/EngineContext.h"
#include "Function/Render/RHI/RHI.h"
#include "Function/Render/RenderResource/Material.h"
#include "Function/Render/RenderResource/Model.h"

#include <array>
#include <cstring>

void RenderNaniteManager::Init()
{
    // 加载早期若buffer为NULL，遍历/消费pass的边被跳过
    // →池化set2的b1进了缓存，后续真buffer就位也换不回来
    //（GPU页读全0xFFFFFFFF案）。常驻小体起步，杜绝"NULL期跳边"形态。
    // 1MB起步=原GrowBuffer翻倍机器从零的首档；页buffer构造期即RW|RT（CLAS build直引页内几何
    // =build input，需ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY）——类型是构造期常量，
    // 不再有stub RW→grown RW|RT的升级路径
    globalPageBuffer.Init(RESOURCE_TYPE_RW_BUFFER | RESOURCE_TYPE_RAY_TRACING, 1024 * 1024);
    hierarchyNodeBuffer.Init(RESOURCE_TYPE_RW_BUFFER, 1024 * 1024);
    hierarchyAttachedBuffer.Init(RESOURCE_TYPE_RW_BUFFER, 1024 * 1024);
    assetTableBuffer.Init(RESOURCE_TYPE_RW_BUFFER, 16);     // ★刀5资产表stub（16行起步，UploadNaniteHierarchy期Reserve自愈扩）
    // 实例表/覆盖域表Init+回注已随12-05实例层归位刀迁RenderMeshManager::Init（双表已随刀5退役）
}

void RenderNaniteManager::Tick()
{
    // 12-05实例层归位刀后本类=纯资产层：无每帧工作
    // （原实例表上传随刀5名单退役整体消亡——资产表在UploadNaniteHierarchy期烙死恒定，零每帧上传）
}

uint32_t RenderNaniteManager::UploadNanitePages(Model* model, const std::vector<NanitePage>& pages)
{
    std::lock_guard<std::mutex> lock(assetsMutex);
    for(auto& record : naniteAssets)
        if(record.model == model) return record.pageBase;      // 幂等：重入跳过

    if(pages.empty()) return 0;

    NaniteAssetRecord record = {};
    record.model = model;
    record.pageBase = globalPageCount;
    record.pageCount = (uint32_t)pages.size();

    // 全局页buffer追加（grow-on-upload：既有页位保义，本批从globalPageCount×128KB起写）。
    // RW|RT=构造期常量：CLAS build直引页内几何=build input，需ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY
    const uint64_t oldBytes = (uint64_t)globalPageCount * NANITE_PAGE_SIZE;
    const uint64_t newBytes = oldBytes + (uint64_t)record.pageCount * NANITE_PAGE_SIZE;
    globalPageBuffer.Reserve(newBytes);
    uint8_t* dst = globalPageBuffer.Data() + oldBytes;
    for(uint32_t i = 0; i < record.pageCount; i++)
        memcpy(dst + (uint64_t)i * NANITE_PAGE_SIZE, pages[i].bytes.data(), NANITE_PAGE_SIZE);

    globalPageCount += record.pageCount;
    if(globalPageCount > 65536)                // clusterID打包{page:16}位宽锚（258上限同源）
        ENGINE_LOG_WARN("[NaniteManager] global page count {} exceeds 16-bit packing (65536)!", globalPageCount);

    naniteAssets.push_back(record);
    return record.pageBase;
}

uint32_t RenderNaniteManager::GetModelPageBase(Model* model)
{
    std::lock_guard<std::mutex> lock(assetsMutex);
    for(auto& record : naniteAssets)
        if(record.model == model) return record.pageBase;
    return 0xFFFFFFFFu;    // 未注册（16-bit位宽锚下不可能的合法页号=哨兵）
}

void RenderNaniteManager::UploadNaniteHierarchy(Model* model, const std::vector<NaniteHierarchyNode>& nodes,
    const std::vector<uint32_t>& attachedRefs, const std::vector<uint32_t>& roots)
{
    std::lock_guard<std::mutex> lock(assetsMutex);
    for(size_t ri = 0; ri < naniteAssets.size(); ri++)
    {
        auto& record = naniteAssets[ri];
        if(record.model != model) continue;
        if(!record.roots.empty()) return;                      // 幂等

        // 全局node/attached追加：树内引用（内部槽childRef=模型内节点下标/叶槽childRef=模型内attached偏移）
        // 上传前统一重定基到全局——shader零平移算术，roots注册侧再加nodeBase
        record.nodeBase = hierarchyNodeCount;
        record.roots = roots;                                  // 模型内下标（全局= nodeBase+roots[s]）

        std::vector<NaniteHierarchyNode> rebased = nodes;      // 模型级共住数组内引用本就数组内自洽
        for(auto& node : rebased)
            for(uint32_t slot = 0; slot < NANITE_HIERARCHY_FANOUT; slot++)
            {
                if(node.slotType[slot] == NANITE_HIERARCHY_SLOT_INTERNAL)
                    node.childRef[slot] += record.nodeBase;
                else if(node.slotType[slot] == NANITE_HIERARCHY_SLOT_LEAF)
                    node.childRef[slot] += hierarchyAttachedCount;
            }

        const uint64_t nodeBytes = (uint64_t)rebased.size() * sizeof(NaniteHierarchyNode);
        const uint64_t oldNodeBytes = (uint64_t)hierarchyNodeCount * sizeof(NaniteHierarchyNode);
        hierarchyNodeBuffer.Reserve(hierarchyNodeCount + rebased.size());
        hierarchyNodeBuffer.SetData((const uint8_t*)rebased.data(), nodeBytes, oldNodeBytes);
        hierarchyNodeCount += (uint32_t)rebased.size();

        const uint64_t attBytes = (uint64_t)attachedRefs.size() * sizeof(uint32_t);
        const uint64_t oldAttBytes = (uint64_t)hierarchyAttachedCount * sizeof(uint32_t);
        hierarchyAttachedBuffer.Reserve(hierarchyAttachedCount + attachedRefs.size());
        hierarchyAttachedBuffer.SetData((const uint8_t*)attachedRefs.data(), attBytes, oldAttBytes);
        hierarchyAttachedCount += (uint32_t)attachedRefs.size();

        // ★刀5资产表行（与roots同生命周期烙定恒定；行号=record下标=A行.naniteResourceEntry——
        // b109瞬态名单的持久接替者：traversal按行取全局根种子走树，零每帧CPU装配）
        NaniteAssetGpuRow assetRow = {};
        assetRow.rootCount = (uint32_t)roots.size();
        for(uint32_t s = 0; s < assetRow.rootCount && s < MAX_SECTION_COUNT_PER_COMPONENT; s++)
            assetRow.roots[s] = record.nodeBase + roots[s];    // 全局节点下标（走树种子）
        assetTableBuffer.Reserve(ri + 1);
        assetTableBuffer.SetData(&assetRow, 1, (uint64_t)ri);
        return;
    }
}

// GetModelAssetLayout已随12-16票据化刀退役（资产层只读口——唯一读者=RT切割静态装配料append，
// append亡则读者亡；根种子直住NANITE_ASSET_TABLE资产行=走树消费口）

uint32_t RenderNaniteManager::GetNaniteAssetRow(Model* model)
{
    // ★刀5资产表行号查询（锁内扫描；墓碑记录model=nullptr不匹配=行号永不复用）
    std::lock_guard<std::mutex> lock(assetsMutex);
    for(uint32_t i = 0; i < (uint32_t)naniteAssets.size(); i++)
        if(naniteAssets[i].model == model) return i;
    return 0xFFFFFFFFu;    // 未注册（异步bake竞态窗）——下帧自愈
}

bool RenderNaniteManager::RegisterRTCard(Model* model, uint32_t clusterCount, uint64_t poolBytes, uint32_t refRegionBase,
    uint32_t& writebackRow, uint32_t& clusterBase)
{
    // RT半脸注册（12-05账本统一刀：RRTM注册执行器调用，账本唯一住址=本类卡）。
    // 幂等=已注册返回既有行；簇基址=全局簇分配器单调分配；
    // ★writebackRow=dense卡行（刀a补丁：RT注册序分配器，非账本数组下标——稀疏行会让按dense数
    //   预留的info/dst/size四件在重写时越界；注册序dense+墓碑保行=行域[0,count)全定义且稳定）
    std::lock_guard<std::mutex> lock(assetsMutex);
    for(auto& record : naniteAssets)
        if(record.model == model)
        {
            if(record.rtRegistered)
            {
                writebackRow = record.writebackRow;
                clusterBase = record.clusterBase;
                return true;
            }
            record.clusterBase = globalClusterCount;
            record.clusterCount = clusterCount;
            record.poolBytes = poolBytes;
            record.refRegionBase = refRegionBase;
            record.rtRegistered = true;
            globalClusterCount += clusterCount;
            record.writebackRow = rtCardCount++;
            writebackRow = record.writebackRow;
            clusterBase = record.clusterBase;
            return true;
        }
    return false;   // 页/树半脸卡不存在（页上传先行契约——调用方WARN跳过，同旧GetModelPageBase哨兵路）
}

bool RenderNaniteManager::IsRTCardRegistered(Model* model)
{
    std::lock_guard<std::mutex> lock(assetsMutex);
    for(auto& record : naniteAssets)
        if(record.model == model) return record.rtRegistered;
    return false;
}

uint32_t RenderNaniteManager::GetRTCardCount()
{
    std::lock_guard<std::mutex> lock(assetsMutex);
    return rtCardCount;    // dense卡行域大小（刀a补丁：=已注册卡数，O(1)；墓碑保行计入域不回收）
}

uint32_t RenderNaniteManager::GetRTCardViews(std::vector<RTCardView>& out)
{
    std::lock_guard<std::mutex> lock(assetsMutex);
    out.clear();
    for(auto& record : naniteAssets)
        if(record.rtRegistered)
            out.push_back({record.model, record.writebackRow, record.refRegionBase});   // ★12-16：rootCount料随descriptor退役
    return (uint32_t)out.size();
}

void RenderNaniteManager::UnregisterNanite(Model* model)
{
    std::lock_guard<std::mutex> lock(assetsMutex);
    for(auto& record : naniteAssets)
    {
        if(record.model == model)
        {
            // 12-05账本统一刀：erase改墓碑（model置空、卡保留）——卡下标=writebackRow/REGION_BASES等
            // 全部RT表行号，erase会平移后继卡下标=行号全错。页/簇区间本就单调分配不回收（空洞留白），
            // 墓碑零额外代价；RT侧旧账本从无erase（retired保活），本刀把删除策略统一成这一种。
            record.model = nullptr;
            return;
        }
    }
}
