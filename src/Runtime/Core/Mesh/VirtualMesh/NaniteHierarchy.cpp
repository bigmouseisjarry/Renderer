#include "NaniteHierarchy.h"
#include "Core/Log/Log.h"
#include "Core/Math/BoundingBox.h"

#include <algorithm>
#include <cassert>
#include <limits>
#include <unordered_map>
#include <unordered_set>
#include <vector>

static_assert(sizeof(NaniteHierarchyNode) == 144);

namespace
{
// ————— 构建期中间节点（UE FIntermediateNode裁剪版：无assembly/实例化概念）—————
struct IntermediateNode
{
    bool isLeaf = false;
    uint32_t groupIndex = 0xFFFFFFFFu;
    BoundingBox box;                        // 叶=组children簇boxBound并集（BVH排序/成本用）
    std::vector<uint32_t> children;         // 内部=子inode下标（≤FANOUT）
};

// 球并集（质心均值+最远点半径——构造性覆盖；UE operator+=同为构造性保证，仅紧度差异，v1起验收姿势）
BoundingSphere UnionSpheres(const std::vector<BoundingSphere>& spheres)
{
    if(spheres.empty()) return BoundingSphere(Vec3::Zero(), 0);
    Vec3 center = Vec3::Zero();
    for(auto& s : spheres) center += s.center;
    center /= float(spheres.size());
    float radius = 0;
    for(auto& s : spheres)
        radius = std::max(radius, (s.center - center).norm() + s.radius);
    return BoundingSphere(center, radius);
}

float SurfaceArea(const BoundingBox& box)
{
    Vec3 e = box.maxBound - box.minBound;
    return 2.0f * (e.x() * e.y() + e.y() * e.z() + e.x() * e.z());
}

// list[begin,end)段内节点box并集
BoundingBox UnionBoxes(const std::vector<IntermediateNode>& nodes, const std::vector<uint32_t>& list,
    uint32_t begin, uint32_t end)
{
    BoundingBox box = {nodes[list[begin]].box.minBound, nodes[list[begin]].box.maxBound};
    for(uint32_t i = begin + 1; i < end; i++)
    {
        box.Merge(nodes[list[i]].box.minBound);
        box.Merge(nodes[list[i]].box.maxBound);
    }
    return box;
}

Vec3 BoxCenter(const BoundingBox& box)
{
    return (box.minBound + box.maxBound) * 0.5f;
}

// ————— UE BVH_SortNodes翻译（NaniteEncodeHierarchy.cpp:2：fanout4=2比特二元分裂排序 —————
// 每层每桶：三轴试排（按box中心坐标），取"两半段表面积和"最低的轴；切片按childSizes数量（非空间中位）
void SortNodes(
    const std::vector<IntermediateNode>& nodes,
    std::vector<uint32_t>& list, uint32_t begin, uint32_t end,
    const uint32_t childSizes[NANITE_HIERARCHY_FANOUT])
{
    for(uint32_t level = 0; level < 2; level++)                        // FANOUT_BITS=2次二元分裂
    {
        const uint32_t numBuckets = 1u << level;
        const uint32_t childrenPerBucket = NANITE_HIERARCHY_FANOUT >> level;
        const uint32_t half = childrenPerBucket >> 1;

        uint32_t bucketStart = begin;
        for(uint32_t bucket = 0; bucket < numBuckets; bucket++)
        {
            const uint32_t firstChild = childrenPerBucket * bucket;

            uint32_t sizes[2] = {};
            for(uint32_t i = 0; i < half; i++)
            {
                sizes[0] += childSizes[firstChild + i];
                sizes[1] += childSizes[firstChild + i + half];
            }
            const uint32_t segBegin = bucketStart;
            const uint32_t segMid = bucketStart + sizes[0];
            const uint32_t segEnd = bucketStart + sizes[0] + sizes[1];
            bucketStart = segEnd;

            if(sizes[0] == 0 || sizes[1] == 0) continue;               // 空半边无排序意义

            auto sortByAxis = [&](uint32_t axis)
            {
                std::sort(list.begin() + segBegin, list.begin() + segEnd,
                    [&](uint32_t a, uint32_t b)
                    {
                        const Vec3 ca = BoxCenter(nodes[a].box);
                        const Vec3 cb = BoxCenter(nodes[b].box);
                        return axis == 0 ? ca.x() < cb.x() : (axis == 1 ? ca.y() < cb.y() : ca.z() < cb.z());
                    });
            };

            float bestCost = std::numeric_limits<float>::max();
            uint32_t bestAxis = 0;
            for(uint32_t axis = 0; axis < 3; axis++)
            {
                sortByAxis(axis);
                const float cost = SurfaceArea(UnionBoxes(nodes, list, segBegin, segMid)) +
                    SurfaceArea(UnionBoxes(nodes, list, segMid, segEnd));
                if(cost < bestCost) { bestCost = cost; bestAxis = axis; }
            }
            if(bestAxis != 2) sortByAxis(bestAxis);                    // 最优轴非最后试排者则重排
        }
    }
}

// ————— UE BuildHierarchyTopDown翻译（:3：完全fanout4树，至多一层部分填充 —————
// 最小化最坏深度：TopSize=不超过N的最大4幂，余量从末子向前摊（大子在后）；bSort=逐层轴排序
uint32_t BuildTopDown(std::vector<IntermediateNode>& nodes, std::vector<uint32_t>& list,
    uint32_t begin, uint32_t end, bool sort)
{
    const uint32_t n = end - begin;
    assert(n >= 1);
    if(n == 1) return list[begin];                                     // 叶子本身即根

    const uint32_t newRoot = (uint32_t)nodes.size();
    nodes.push_back(IntermediateNode{});

    if(n <= NANITE_HIERARCHY_FANOUT)
    {
        nodes[newRoot].children.assign(list.begin() + begin, list.begin() + end);
        return newRoot;
    }

    uint32_t topSize = NANITE_HIERARCHY_FANOUT;
    while(topSize * NANITE_HIERARCHY_FANOUT <= n) topSize *= NANITE_HIERARCHY_FANOUT;
    const uint32_t smallChildSize = topSize / NANITE_HIERARCHY_FANOUT;
    const uint32_t maxExcessPerChild = topSize - smallChildSize;

    uint32_t childSizes[NANITE_HIERARCHY_FANOUT];
    uint32_t excess = n - topSize;
    for(int32_t i = NANITE_HIERARCHY_FANOUT - 1; i >= 0; i--)
    {
        const uint32_t childExcess = std::min(excess, maxExcessPerChild);
        childSizes[i] = smallChildSize + childExcess;
        excess -= childExcess;
    }
    assert(excess == 0);

    if(sort) SortNodes(nodes, list, begin, end, childSizes);

    uint32_t offset = begin;
    for(uint32_t i = 0; i < NANITE_HIERARCHY_FANOUT; i++)
    {
        const uint32_t child = BuildTopDown(nodes, list, offset, offset + childSizes[i], sort);
        nodes[newRoot].children.push_back(child);                      // UE序列点注意：先取返回再push
        offset += childSizes[i];
    }
    return newRoot;
}

// ————— UE BuildHierarchyLODRoots翻译（:3：bin根的顶层链 —————
// 最粗3个bin根直挂根节点+其余递归（ChainLevels=1起步：一层链后余量TopDown不排序）
uint32_t BuildLODRoots(std::vector<IntermediateNode>& nodes, std::vector<uint32_t>& list,
    uint32_t begin, uint32_t end, uint32_t chainLevels)
{
    const uint32_t n = end - begin;
    assert(n >= 1);
    if(n == 1) return list[begin];

    if(n <= NANITE_HIERARCHY_FANOUT)
    {
        const uint32_t newRoot = (uint32_t)nodes.size();
        nodes.push_back(IntermediateNode{});
        nodes[newRoot].children.assign(list.begin() + begin, list.begin() + end);
        return newRoot;
    }

    if(chainLevels == 0) return BuildTopDown(nodes, list, begin, end, false);

    const uint32_t newRoot = (uint32_t)nodes.size();
    nodes.push_back(IntermediateNode{});
    nodes[newRoot].children.assign(list.begin() + end - 3, list.begin() + end);    // 最粗3个bin根直挂
    const uint32_t child = BuildLODRoots(nodes, list, begin, end - 3, chainLevels - 1);
    nodes[newRoot].children.push_back(child);
    return newRoot;
}

// ————— UE BuildHierarchyRecursive翻译（:1：后序发射f32节点 —————
// 叶子槽=组数据（球=组lodBound，min=组children最小lodError，maxParent=组parentLodError）；
// 内部槽=递归后卷积子节点活跃槽位（球折叠/min取min/maxParent取max）——包含与单调是构造保证
uint32_t EmitRecursive(
    const std::vector<IntermediateNode>& inodes, uint32_t inodeIndex,
    const std::vector<MeshClusterRef>& clusters,
    const std::vector<MeshClusterGroup>& groups,
    const std::vector<uint32_t>& clusterWherePacked,
    NaniteHierarchyBuildResult& out)
{
    assert(!inodes[inodeIndex].isLeaf);                                // UE check：发射入口必为内部节点
    const uint32_t hIndex = (uint32_t)out.nodes.size();
    out.nodes.push_back(NaniteHierarchyNode{});

    for(uint32_t slot = 0; slot < inodes[inodeIndex].children.size(); slot++)
    {
        assert(slot < NANITE_HIERARCHY_FANOUT);
        const uint32_t childInode = inodes[inodeIndex].children[slot];

        if(inodes[childInode].isLeaf)
        {
            const auto& group = groups[inodes[childInode].groupIndex];

            float minError = std::numeric_limits<float>::max();        // UE Part.MinLODError=组children最小
            for(uint32_t c : group.clusters) minError = std::min(minError, clusters[c]->lodError);

            NaniteHierarchyNode& hnode = out.nodes[hIndex];            // 叶分支无递归，引用稳定
            hnode.slotType[slot] = NANITE_HIERARCHY_SLOT_LEAF;
            hnode.lodBounds[slot][0] = group.lodBound.center.x();
            hnode.lodBounds[slot][1] = group.lodBound.center.y();
            hnode.lodBounds[slot][2] = group.lodBound.center.z();
            hnode.lodBounds[slot][3] = group.lodBound.radius;
            hnode.minLODError[slot] = minError;
            hnode.maxParentLODError[slot] = group.parentLodError;
            hnode.childRef[slot] = (uint32_t)out.attachedRefs.size();
            hnode.numChildren[slot] = (uint32_t)group.clusters.size();
            for(uint32_t c : group.clusters) out.attachedRefs.push_back(clusterWherePacked[c]);
        }
        else
        {
            const uint32_t childH = EmitRecursive(inodes, childInode, clusters, groups, clusterWherePacked, out);

            const NaniteHierarchyNode& childNode = out.nodes[childH];
            std::vector<BoundingSphere> spheres;                       // 卷积子节点活跃槽位
            float minError = std::numeric_limits<float>::max();
            float maxParentError = 0;
            for(uint32_t j = 0; j < NANITE_HIERARCHY_FANOUT; j++)
            {
                if(childNode.slotType[j] == NANITE_HIERARCHY_SLOT_DISABLED) continue;
                spheres.push_back(BoundingSphere(
                    Vec3(childNode.lodBounds[j][0], childNode.lodBounds[j][1], childNode.lodBounds[j][2]),
                    childNode.lodBounds[j][3]));
                minError = std::min(minError, childNode.minLODError[j]);
                maxParentError = std::max(maxParentError, childNode.maxParentLODError[j]);
            }
            const BoundingSphere sphere = UnionSpheres(spheres);

            NaniteHierarchyNode& hnode = out.nodes[hIndex];            // 递归后重取（push可能扩容）
            hnode.slotType[slot] = NANITE_HIERARCHY_SLOT_INTERNAL;
            hnode.lodBounds[slot][0] = sphere.center.x();
            hnode.lodBounds[slot][1] = sphere.center.y();
            hnode.lodBounds[slot][2] = sphere.center.z();
            hnode.lodBounds[slot][3] = sphere.radius;
            hnode.minLODError[slot] = minError;
            hnode.maxParentLODError[slot] = maxParentError;
            hnode.childRef[slot] = childH;
            hnode.numChildren[slot] = 0;
        }
    }
    return hIndex;
}
} // namespace

void BuildNaniteHierarchy(
    const std::vector<MeshClusterRef>& clusters,
    const std::vector<MeshClusterGroup>& groups,
    const std::vector<uint32_t>& clusterWherePacked,
    NaniteHierarchyBuildResult& out)
{
    assert(clusters.size() == clusterWherePacked.size());
    if(groups.empty()) return;

    // 分桶：组叶子钉在mipLevel+1档（UE语义：Node.MipLevel=Group.MipLevel+1——mip L组的数据描述L+1层表示）
    uint32_t maxBin = 0;
    for(auto& group : groups) maxBin = std::max(maxBin, group.mipLevel + 1);
    std::vector<std::vector<uint32_t>> bins(maxBin + 1);

    std::vector<IntermediateNode> inodes;
    inodes.reserve(groups.size() + groups.size() / 2);
    for(uint32_t g = 0; g < groups.size(); g++)
    {
        IntermediateNode leaf;
        leaf.isLeaf = true;
        leaf.groupIndex = g;
        if(!groups[g].clusters.empty())                              // 排序用box=children簇boxBound并集
        {
            const auto& first = clusters[groups[g].clusters[0]]->boxBound;
            leaf.box = BoundingBox{first.minBound, first.maxBound};
            for(uint32_t i = 1; i < groups[g].clusters.size(); i++)
            {
                leaf.box.Merge(clusters[groups[g].clusters[i]]->boxBound.minBound);
                leaf.box.Merge(clusters[groups[g].clusters[i]]->boxBound.maxBound);
            }
        }
        bins[groups[g].mipLevel + 1].push_back((uint32_t)inodes.size());
        inodes.push_back(std::move(leaf));
    }

    // 逐bin fanout4 BVH + LevelRoots（不满4子的bin根拆散成多根——UE:6
    std::vector<uint32_t> levelRoots;
    for(uint32_t bin = 0; bin <= maxBin; bin++)
    {
        if(bins[bin].empty()) continue;
        const uint32_t root = BuildTopDown(inodes, bins[bin], 0, (uint32_t)bins[bin].size(), true);
        if(inodes[root].isLeaf || inodes[root].children.size() == NANITE_HIERARCHY_FANOUT)
            levelRoots.push_back(root);                               // 叶/满节点：直接当bin根
        else
            for(uint32_t child : inodes[root].children) levelRoots.push_back(child);   // 拆散
    }
    if(levelRoots.empty()) return;

    // 顶层链（最粗3直挂+递归，ChainLevels=1——UE:678）
    uint32_t root = BuildLODRoots(inodes, levelRoots, 0, (uint32_t)levelRoots.size(), 1);

    // 单叶section包装（UE NumNewNodes==1分支）：根须为内部节点（EmitRecursive契约）
    if(inodes[root].isLeaf)
    {
        const uint32_t wrap = (uint32_t)inodes.size();
        inodes.push_back(IntermediateNode{});
        inodes[wrap].children.push_back(root);
        root = wrap;
    }

    out.roots.push_back(EmitRecursive(inodes, root, clusters, groups, clusterWherePacked, out));
}

void VerifyNaniteHierarchy(
    const std::vector<MeshClusterRef>& clusters,
    const std::vector<MeshClusterGroup>& groups,
    const std::vector<uint32_t>& clusterWherePacked,
    const std::vector<NaniteHierarchyNode>& nodes,
    const std::vector<uint32_t>& attachedRefs,
    const uint32_t* roots, uint32_t rootCount)
{
    // packed→簇下标反查
    std::unordered_map<uint32_t, uint32_t> packedToCluster;
    packedToCluster.reserve(clusters.size());
    for(uint32_t c = 0; c < clusters.size(); c++)
        packedToCluster[clusterWherePacked[c]] = c;

    // 叶→group精确映射：发射按groups[g].clusters顺序append attached——叶子槽首ref=组首簇的packed ref
    std::unordered_map<uint32_t, uint32_t> firstRefToGroup;
    for(uint32_t g = 0; g < groups.size(); g++)
        if(!groups[g].clusters.empty())
            firstRefToGroup[clusterWherePacked[groups[g].clusters[0]]] = g;

    // 1. 树走查：可达性/结构/包含/单调（每节点恰被引用一次=纯树）+叶子账（每group恰一叶）
    //    只走本section roots可达的节点——nodes数组模型级共住，前面section的节点不在本组域
    std::vector<uint32_t> clusterVisitCount(clusters.size(), 0);
    std::vector<uint32_t> nodeVisitCount(nodes.size(), 0);
    std::vector<uint32_t> groupLeafTally(groups.size(), 0);
    uint32_t unidentifiedLeaves = 0;
    uint32_t errors = 0;

    std::vector<uint32_t> stack(roots, roots + rootCount);
    while(!stack.empty())
    {
        const uint32_t nodeIndex = stack.back();
        stack.pop_back();
        if(nodeIndex >= nodes.size()) { LOG_DEBUG("[NaniteHierarchyVerify] node index OOB: %d", nodeIndex); errors++; return; }

        const NaniteHierarchyNode& node = nodes[nodeIndex];
        if(nodeVisitCount[nodeIndex]++ > 0) { LOG_DEBUG("[NaniteHierarchyVerify] node %d referenced multiple times (not a tree)", nodeIndex); errors++; }

        for(uint32_t slot = 0; slot < NANITE_HIERARCHY_FANOUT; slot++)
        {
            if(node.slotType[slot] == NANITE_HIERARCHY_SLOT_DISABLED) continue;

            if(node.slotType[slot] == NANITE_HIERARCHY_SLOT_LEAF)
            {
                if(node.childRef[slot] + node.numChildren[slot] > attachedRefs.size())
                { LOG_DEBUG("[NaniteHierarchyVerify] node %d slot %d attached range OOB", nodeIndex, slot); errors++; continue; }
                if(auto it = firstRefToGroup.find(attachedRefs[node.childRef[slot]]); it != firstRefToGroup.end())
                    groupLeafTally[it->second]++;
                else
                    unidentifiedLeaves++;
                for(uint32_t i = 0; i < node.numChildren[slot]; i++)
                {
                    auto it = packedToCluster.find(attachedRefs[node.childRef[slot] + i]);
                    if(it == packedToCluster.end())
                    { LOG_DEBUG("[NaniteHierarchyVerify] unknown attached ref %d", attachedRefs[node.childRef[slot] + i]); errors++; }
                    else clusterVisitCount[it->second]++;
                }
            }
            else                                                        // internal：子节点结构+卷积不变式
            {
                const uint32_t childIndex = node.childRef[slot];
                if(childIndex >= nodes.size())
                { LOG_DEBUG("[NaniteHierarchyVerify] node %d slot %d child OOB: %d", nodeIndex, slot, childIndex); errors++; continue; }
                stack.push_back(childIndex);

                const NaniteHierarchyNode& child = nodes[childIndex];
                const Vec3 nc(node.lodBounds[slot][0], node.lodBounds[slot][1], node.lodBounds[slot][2]);
                for(uint32_t j = 0; j < NANITE_HIERARCHY_FANOUT; j++)
                {
                    if(child.slotType[j] == NANITE_HIERARCHY_SLOT_DISABLED) continue;
                    const Vec3 cc(child.lodBounds[j][0], child.lodBounds[j][1], child.lodBounds[j][2]);
                    if((nc - cc).norm() + child.lodBounds[j][3] > node.lodBounds[slot][3] * (1.0f + 1e-3f) + 1e-4f)
                    { LOG_DEBUG("[NaniteHierarchyVerify] node %d slot %d sphere does not contain child %d slot %d", nodeIndex, slot, childIndex, j); errors++; }
                    if(child.minLODError[j] < node.minLODError[slot] * (1.0f - 1e-4f) - 1e-6f)
                    { LOG_DEBUG("[NaniteHierarchyVerify] node %d slot %d minLODError %.6f > child %d slot %d %.6f", nodeIndex, slot, node.minLODError[slot], childIndex, j, child.minLODError[j]); errors++; }
                    if(child.maxParentLODError[j] > node.maxParentLODError[slot] * (1.0f + 1e-4f) + 1e-6f)
                    { LOG_DEBUG("[NaniteHierarchyVerify] node %d slot %d maxParentLODError %.6f < child %d slot %d %.6f", nodeIndex, slot, node.maxParentLODError[slot], childIndex, j, child.maxParentLODError[j]); errors++; }
                }
            }
        }
    }

    // 2. 叶子账汇总（走查中已按首ref记账）：每group恰一叶=每层完备划分的树侧投影
    if(unidentifiedLeaves)
    { LOG_DEBUG("[NaniteHierarchyVerify] %d leaf slots with unknown group", unidentifiedLeaves); errors++; }
    uint32_t badLeafTally = 0;
    for(uint32_t g = 0; g < groups.size(); g++)
        if(groupLeafTally[g] != 1) badLeafTally++;
    if(badLeafTally)
        LOG_DEBUG("[NaniteHierarchyVerify] %d groups with leaf-slot tally != 1 (emit coverage suspect)", badLeafTally);

    // 3. 簇可达性
    uint32_t unreached = 0;
    for(uint32_t c = 0; c < clusters.size(); c++)
        if(clusterVisitCount[c] == 0) unreached++;
    if(unreached)
        LOG_DEBUG("[NaniteHierarchyVerify] %d clusters unreachable", unreached);

    // 4. DAG链到根（死端量化）：group→含其父簇的组→…→顶层（maxMip）组。
    //    走不到=该组区域在更高bin无任何表示=切割洞（SplitCluster ladder的已知残留，方案fork在案）
    std::vector<uint32_t> ownerGroup(clusters.size(), 0xFFFFFFFFu);
    for(uint32_t g = 0; g < groups.size(); g++)
        for(uint32_t c : groups[g].clusters) ownerGroup[c] = g;
    uint32_t maxMip = 0;
    for(auto& group : groups) maxMip = std::max(maxMip, group.mipLevel);

    uint32_t deadGroups = 0;
    for(uint32_t g = 0; g < groups.size(); g++)
    {
        if(groups[g].mipLevel == maxMip) continue;                    // 顶层组即终点
        std::unordered_set<uint32_t> visited;
        std::vector<uint32_t> chain = {g};
        bool reachedTop = false;
        while(!chain.empty())
        {
            const uint32_t cur = chain.back();
            chain.pop_back();
            if(cur == 0xFFFFFFFFu || !visited.insert(cur).second) continue;
            if(groups[cur].mipLevel == maxMip) { reachedTop = true; break; }
            for(uint32_t p : groups[cur].parentClusters)
                if(ownerGroup[p] != 0xFFFFFFFFu) chain.push_back(ownerGroup[p]);
        }
        if(!reachedTop) deadGroups++;
    }
    if(deadGroups)
        LOG_DEBUG("[NaniteHierarchyVerify] %d groups cannot reach top mip via parent chain (coarse-bin holes)", deadGroups);

    if(errors == 0 && unreached == 0 && badLeafTally == 0 && deadGroups == 0)
        LOG_DEBUG("[NaniteHierarchyVerify] all green (%d nodes, %d groups, %d clusters)",
            (uint32_t)nodes.size(), (uint32_t)groups.size(), (uint32_t)clusters.size());

    // 构建统计（原Model层ENGINE_LOG_INFO收编于此；无条件打印=stats非verdict，verify挂时是诊断上下文）
    LOG_DEBUG("Nanite hierarchy (fanout4 forest, model-level): %d nodes, %d attached refs, %d roots",
        (uint32_t)nodes.size(), (uint32_t)attachedRefs.size(), rootCount);
}
