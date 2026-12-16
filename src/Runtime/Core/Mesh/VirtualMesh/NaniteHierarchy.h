#pragma once

#include "Core/Mesh/VirtualMesh/MeshCluster.h"
#include "Core/Mesh/VirtualMesh/NanitePage.h"

#include <cstdint>
#include <vector>

// Nanite层级树：UE式fanout4多根森林——NaniteEncodeHierarchy.cpp直接翻译。
//
// 
//   1. 逐bin（组按mipLevel+1分桶）对组叶子建fanout4完全BVH（TopDown+轴排序，最小化最坏深度）
//   2. 各bin根不满4子则拆散——子节点直接当LevelRoot（多根森林的来源）
//   3. 顶层BuildHierarchyLODRoots：最粗3个bin根直挂根节点+其余bin根走TopDown子树（链式）
//   4. BuildHierarchyRecursive后序发射：叶子槽=组数据，内部槽=子节点活跃槽位卷积（球折叠/min误差/min父误差max）
// 叶子=每层的组，纯空间+分层BVH；parentClusters只在DAG层有意义
//
// 槽位语义（对齐UE UnpackHierarchyNodeSlice/NaniteClusterCulling.usf:2：
//   · internal槽：childRef=子节点下标（nodes数组内），numChildren=0
//   · leaf槽：childRef=attachedRefs[]区间起点，numChildren=组children簇数
//   · 禁用槽：slotType=0（节点不满4子）
//   · MaxParentLODError=停在此槽所接受表示的误差上界（运行时阈值∝它——越大越早停在此）：
//     叶子槽=组parentLodError（=max(children lodError, 简化误差)，BuildParentClusters构造性保证）
//   · MinLODError=子树最小簇lodError（叶子槽=组children最小——最小细节下限）
// 球包含是构造保证（UnionSpheres质心+最远点逐球折叠）非注释愿望——2c BoundingSphere案的教训
//   （UE侧operator+=同为构造性覆盖：双球最小跨接+checkSlow(IsInside)）。

static constexpr uint32_t NANITE_HIERARCHY_FANOUT = 4;

enum NaniteHierarchySlotType : uint32_t
{
    NANITE_HIERARCHY_SLOT_DISABLED = 0,
    NANITE_HIERARCHY_SLOT_LEAF = 1,       // 组叶子（attached=组children簇引用）
    NANITE_HIERARCHY_SLOT_INTERNAL = 2,   // 内部槽（childRef=子节点下标）
};

// 树节点（GPU直读POD，f32不打包——
struct NaniteHierarchyNode
{
    float lodBounds[NANITE_HIERARCHY_FANOUT][4];            // 槽位子树LODBounds并集球（xyz+radius）
    float minLODError[NANITE_HIERARCHY_FANOUT];             // 槽位子树最小簇lodError
    float maxParentLODError[NANITE_HIERARCHY_FANOUT];       // 槽位子树最大parentLodError
    uint32_t childRef[NANITE_HIERARCHY_FANOUT];             // internal=子节点下标 leaf=attachedRefs区间起点
    uint32_t numChildren[NANITE_HIERARCHY_FANOUT];          // leaf=组children簇数 internal=0
    uint32_t slotType[NANITE_HIERARCHY_FANOUT] = {0, 0, 0, 0};
};

struct NaniteHierarchyBuildResult
{
    std::vector<NaniteHierarchyNode> nodes;        // 模型级节点数组（多section append共住）
    std::vector<uint32_t> attachedRefs;            // attached簇引用{page:16,clusterInPage:16}（全局页号）
    std::vector<uint32_t> roots;                   // 根节点下标（每section一根；2d遍历入口）
};

// 逐section构建（append进out）。clusterWherePacked=本section每簇打包引用（全局页号）
void BuildNaniteHierarchy(
    const std::vector<MeshClusterRef>& clusters,
    const std::vector<MeshClusterGroup>& groups,
    const std::vector<uint32_t>& clusterWherePacked,
    NaniteHierarchyBuildResult& out);

// CPU检测台：叶子账（每group恰一叶+可达性）+簇attached账+球包含+误差单调+DAG链到根（死端量化）。
// roots传本section的切片（模型级共住时逐节验证）
void VerifyNaniteHierarchy(
    const std::vector<MeshClusterRef>& clusters,
    const std::vector<MeshClusterGroup>& groups,
    const std::vector<uint32_t>& clusterWherePacked,
    const std::vector<NaniteHierarchyNode>& nodes,
    const std::vector<uint32_t>& attachedRefs,
    const uint32_t* roots, uint32_t rootCount);
