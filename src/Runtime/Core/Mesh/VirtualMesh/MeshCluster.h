#pragma once

#include "Core/Mesh/Mesh.h"
#include "Function/Global/Definations.h"

#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

#include <cassert>
#include <cstdint>

class MeshCluster 
{
public:
    static const uint32_t CLUSTER_SIZE = CLUSTER_TRIANGLE_SIZE;   //Cluster内最大三角形数目
    // 簇顶点数上限（UE NANITE_MAX_CLUSTER_VERTICES；=VK_NV_cluster_acceleration_structure的maxVerticesPerCluster=256，
    // 超限=CLAS构建FATAL）。碎片多的簇顶点数可达3×CLUSTER_SIZE=384 → ConstrainClusterVertices对半拆
    static constexpr uint32_t MAX_CLUSTER_VERTICES = 256;

    std::shared_ptr<Mesh> mesh;             //包含顶点和索引信息

    BoundingBox boxBound;                  //cluster自身的包围盒
    BoundingSphere sphereBound;

    uint32_t mipLevel;                     //mip层级
    BoundingSphere lodBound;               //创建该cluster的group的包围盒，没有则为自身包围盒
    float lodError;                        //创建该cluster的group的误差，没有则为0

    std::vector<uint32_t> externalEdges;   //{ clusterID, halfEdge_id }
    // 生成组烙印（UE FCluster::GeneratingGroupIndex同形，Cluster.h:288）：叶子=~0u（无生成组）；
    // 父簇=生它的组的下标（BuildParentClusters烙）。GroupClusters分组时 :740 另作"我加入的组"盖章（下一层的生成组身份）。
    // 读者=GroupClusters的bSiblings兄弟判定（同生成组簇对共享边降权12，ClusterDAG.cpp:4
    uint32_t groupID = ~0u;
    uint32_t triangleCountReal = 0;        //真实三角形数

    // v2逐三角材质账本（UE FCluster::MaterialIndexes同形——材质单位=三角形非顶点）。
    // 值=Section下标（稳定身份；GPU侧组件覆盖域经OBJECTS per-Section行解析）。
    // 简化守恒链：异标签顶点间必有边=材质缝=焊接键不焊→wedge→meshopt seam对成双坍缩永不并合
    // →父层逐三角标签=vertexLabels[输出索引]直查（顶点号跨简化稳定，零运输）。
    // MaterializeClusterRanges后恒为"排序连续"形态（同标签三角相邻），页票据据此扫描成run
    std::vector<uint32_t> materialIndexes;

    void FixSize() //将三角形数目补齐到CLUSTER_SIZE
    {
        int size = mesh->index.size();
        assert(size % 3 == 0 && size > 0);
        uint32_t last = mesh->index[size - 1];

        triangleCountReal = size / 3;      //补齐前记账

        mesh->index.resize(MeshCluster::CLUSTER_SIZE * 3);
        for (int i = size; i < mesh->index.size(); i++) mesh->index[i] = last;
    }

};
typedef std::shared_ptr<MeshCluster> MeshClusterRef;

// 组=Build期transient数据包（值语义，无共享所有权；树建完即弃）——序列化已随VirtualMesh::clusterGroups退役
struct MeshClusterGroup
{
    static const uint32_t GROUP_SIZE = CLUSTER_GROUP_SIZE;      //ClusterGroup内最大Cluster数目

    uint32_t mipLevel;                         //mip层级
    BoundingSphere lodBound;                   //group的包围盒，取直接构成它的全部cluster包围盒的包围盒
    float parentLodError;                     //group的误差，取直接构成它的全部cluster误差和它简化误差的最大值;
                                                //也就是说，所有用到该group生成的新cluster的cluster/group的误差都不比这个值小

    std::vector<std::pair<uint32_t, uint32_t>> externalEdges;  //{ clusterID, halfEdge_id }
    std::vector<uint32_t> clusters;                             //对cluster数组的下标
    std::vector<uint32_t> parentClusters;                       //本组简化产出的父簇下标
};

void ClusterTriangles(
    const std::shared_ptr<Mesh>& mesh,
    const std::vector<uint32_t>& triangleLabels,   // 逐三角材质标签（Section下标；与mesh三角序对齐）
    std::vector<MeshClusterRef>& clusters);

void GroupClusters(
    std::vector<MeshClusterRef>& clusters,
    uint32_t offset,
    uint32_t numCluster,
    std::vector<MeshClusterGroup>& clusterGroups,
    uint32_t mipLevel);

// ——刀K（UE锁语义对齐）：组外边表——
// 键=某簇border边的无序位置对（3×float位模式FNV-1a，与密封检测同键），值=拥有该边的簇下标列表。
// VirtualMesh::Build 逐层建一次（该层全部簇），供 BuildParentClusters 判定"本组的border边是否与
// 层内组外簇共享"=组外边（UE ExternalEdges：ClusterDAG.cpp:227-352 FindAdjacentClusters 位置对匹配；
// UE只锁这些边的端点 Cluster.cpp:6
struct BorderKeyHash
{
    size_t operator()(const std::pair<uint64_t, uint64_t>& k) const
    {
        uint64_t h = k.first ^ (k.second * 1099511628211ull);
        h ^= h >> 31; h *= 0xBF58476D1CE4E5B9ull; h ^= h >> 29;
        return (size_t)h;
    }
};
using BorderKeyTable = std::unordered_map<std::pair<uint64_t, uint64_t>, std::vector<uint32_t>, BorderKeyHash>;

// 收集 [offset, offset+numCluster) 全部簇的border边键 → 表（每层一次，层内各组共用）
void BuildLevelBorderTable(
    const std::vector<MeshClusterRef>& clusters,
    uint32_t offset,
    uint32_t numCluster,
    BorderKeyTable& table);

void BuildParentClusters(
    MeshClusterGroup& clusterGroup,
    std::vector<MeshClusterRef>& clusters,
    const BorderKeyTable& levelBorders,
    uint32_t groupIndex);       //本组在clusterGroups里的下标（父簇groupID生成组烙印用）

// v2簇材质区间化（UE BuildMaterialRanges语义直译，Cluster.cpp:18——
// 逐簇（clusters[begin..end)）：按标签稳定排序三角（同标签连续=run数收敛到distinct材质数），
// 重排index/materialIndexes/externalEdges。**不为材质分簇**
// 内联3+溢出页数据段；分裂在粗层每级重拆=簇数膨胀+终止震荡）。须在FixSize前调用（真实三角域）
void MaterializeClusterRanges(std::vector<MeshClusterRef>& clusters, uint32_t begin, uint32_t end);

// 顶点数超限拆簇（UE ConstrainClusters：NaniteEncodeConstrain.cpp:2——Build末、FixSize前调用（真实三角域）
void ConstrainClusterVertices(std::vector<MeshClusterRef>& clusters, std::vector<MeshClusterGroup>& groups);