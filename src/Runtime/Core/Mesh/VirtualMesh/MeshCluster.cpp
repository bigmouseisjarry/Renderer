
#include "MeshCluster.h"

#include "Core/Log/Log.h"
#include "Core/Math/Math.h"
#include "Core/Mesh/TangentSpace.h"
#include "Partitioner.h"
#include "Core/Mesh/MeshOptimizor/MeshOptimizor.h"
#include "Core/Math/Hash.h"
#include "NanitePage.h"          // v2NANITE_INLINE_MATERIAL_RANGES（内联票据条数）
// #include "../bounding_box.h"
// #include "../mesh_optimizor/mesh_optimizor.h"
// #include "../../math/hash_table.h"
// #include "../../math/hash.h"

#include <assert.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <queue>
#include <set>
#include <span>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

// 将原来的数位以2个0分隔：10111->1000001001001，用于生成莫顿码 
inline uint32_t ExpandBits(uint32_t v) 
{
    v = (v * 0x00010001u) & 0xFF0000FFu;
    v = (v * 0x00000101u) & 0x0F00F00Fu;
    v = (v * 0x00000011u) & 0xC30C30C3u;
    v = (v * 0x00000005u) & 0x49249249u;
    return v;
}

// 莫顿码，要求 0<=x,y,z<=1
uint32_t Morton3D(Vec3 p) 
{
    uint32_t x = p.x() * 1023;
    uint32_t y = p.y() * 1023;
    uint32_t z = p.z() * 1023;
    x = ExpandBits(x);
    y = ExpandBits(y);
    z = ExpandBits(z);
    return x | (y << 1) | (z << 2);              // UE：MortonCode3(X) | (MortonCode3(Y)<<1) | (MortonCode3(Z)<<2)（GraphPartitioner.h:
}

Vec3 GetTriangleCenter(
    uint32_t triangleIndex, 
    const std::shared_ptr<Mesh>& mesh)
{
    auto& indices = mesh->index;
    auto& positions = mesh->position;

    Vec3 p0 = positions[indices[triangleIndex * 3]];
    Vec3 p1 = positions[indices[triangleIndex * 3 + 1]];
    Vec3 p2 = positions[indices[triangleIndex * 3 + 2]];

    Vec3 center = (p0 + p1 + p2) * (1.0f / 3.0f);
    return center;
}

// UE FGraphPartitioner::BuildLocalityLinks（GraphPartitioner.h:：莫顿码排序后在互不连通的孤岛间按邻近补空间边。
// 只收集连边返回（唯一有序对）——不改图也不改并查集，入图与边权由调用方做（UE：AddLocalityLinks权1 vs 共享边4*65）。
// groupIndexes=逐元素分组标签（UE：MaterialIndexes）——只连同组元素（全0=无限制）。
// 守卫runLength<128=长run在空间上已连续（靠共享边即可）；故本步不保证全图连通（UE亦无此保证）。
// UE是GetCenter回调模板（三角层=三角心 ClusterDAG.cpp:145、簇层=簇盒心 :410）——此处拆成"元素中心数组"通用体
// +下方三角层薄封装，两层共用同一份实现
std::set<std::pair<uint32_t, uint32_t>> BuildLocalityLinksFromCenters(
    const std::vector<Vec3>& centers,
    const Vec3& boundMin, const Vec3& boundMax,
    const std::vector<uint32_t>& groupIndexes,
    PartitionGraph& graph)
{
    std::set<std::pair<uint32_t, uint32_t>> localityLinks;

    uint32_t triangleSize = (uint32_t)centers.size();                           // 元素数（三角层=三角数；簇层=簇数）
    if(triangleSize == 0) return localityLinks;

    Vec3 extent = boundMax - boundMin;
    float maxLength = std::max(std::max(extent.x(), extent.y()), extent.z());
    if(maxLength <= 0.0f) return localityLinks;                                  // 全部重合于一点：无空间序可言


    std::vector<uint32_t> newTriangleIndex(triangleSize);                //莫顿码排序后的三角形的索引
    std::vector<uint32_t> sortKeys(triangleSize);
    std::vector<uint32_t> sortTo(triangleSize);                            //new_indices的反向索引
    std::vector<std::pair<uint32_t, uint32_t>> islandRuns(triangleSize);   //排序后各三角形对应的连通分量的起始和终止下标

    for(uint32_t i = 0; i < triangleSize; i++)    //计算各三角面相对位置，莫顿码编码
    {
        Vec3 center = centers[i];
        Vec3 centerLocal = (center - boundMin) * (1 / maxLength);  

        uint32_t morton = Morton3D(centerLocal);
        sortKeys[i] = morton;
    }

    // UE: RadixSort32排序
    // 按照莫顿码重新索引三角形序列
    for (int i = 0; i < triangleSize; i++) { newTriangleIndex[i] = i; }
    std::sort(newTriangleIndex.begin(), newTriangleIndex.end(),
        [&](uint32_t i, uint32_t j) {
            return sortKeys[i] < sortKeys[j] ||
                   (sortKeys[i] == sortKeys[j] && i < j);     // 同码按下标决胜=稳定序（UE RadixSort32为稳定排序）
        });

    for (int i = 0; i < triangleSize; i++) { sortTo[newTriangleIndex[i]] = i; }

    // Run length acceleration
    // Range of identical islandID denoting that elements are connected.
    // Used for jumping past connected elements to the next nearby disjoint element.
    {
        uint32_t runIslandID = 0;
        uint32_t runFirstElement = 0;

        for (uint32_t i = 0; i < triangleSize; i++)
        {
            uint32_t islandID = graph.Find(newTriangleIndex[i]); //找到该三角形所属的连通分量

            if (runIslandID != islandID)
            {
                // We found the end so rewind to the beginning of the run and fill.
                for (uint32_t j = runFirstElement; j < i; j++)
                {
                    islandRuns[j].second = i - 1;
                }

                // Start the next run
                runIslandID = islandID;
                runFirstElement = i;
            }

            islandRuns[i].first = runFirstElement;
        }
        // Finish the last run
        for (uint32_t j = runFirstElement; j < triangleSize; j++)
        {
            islandRuns[j].second = triangleSize - 1;
        }
    }

    for (uint32_t i = 0; i < triangleSize; i++)
    {
        uint32_t index = newTriangleIndex[i];

        uint32_t runLength = islandRuns[i].second - islandRuns[i].first + 1;
        if (runLength < 128)
        {         
            Vec3 center = centers[index];
            uint32_t islandID = graph.parents[index];
            uint32_t groupID = groupIndexes[index];

            const uint32_t maxLinksPerElement = 5;

            uint32_t closestindex[maxLinksPerElement];
            float  closestDist2[maxLinksPerElement];
            for (int k = 0; k < maxLinksPerElement; k++)
            {
                closestindex[k] = ~0u;
                closestDist2[k] = 3.402823466e+38F;
            }

            for (int direction = 0; direction < 2; direction++)
            {
                uint32_t limit = direction ? triangleSize - 1 : 0;
                uint32_t Step = direction ? 1 : -1;

                uint32_t adj = i;
                for (int iterations = 0; iterations < 16; iterations++)
                {
                    if (adj == limit)
                        break;
                    adj += Step;

                    uint32_t adjIndex = newTriangleIndex[adj];
                    uint32_t adjIslandID = graph.parents[adjIndex];

                    if (islandID == adjIslandID || groupID != groupIndexes[adjIndex])   // 同孤岛或不同组=不连
                    {
                        // Skip past this run
                        if (direction)
                            adj = islandRuns[adj].second;
                        else
                            adj = islandRuns[adj].first;
                    }
                    else
                    {
                        // Add to sorted list
                        float adjDist2 = (center - centers[adjIndex]).squaredNorm();
                        for (int k = 0; k < maxLinksPerElement; k++)
                        {
                            if (adjDist2 < closestDist2[k])
                            {
                                std::swap(adjIndex, closestindex[k]);
                                std::swap(adjDist2, closestDist2[k]);
                            }
                        }
                    }
                }
            }
     
            for (int k = 0; k < maxLinksPerElement; k++)
            {
                if (closestindex[k] != ~0u)
                {
                    // Add both directions（唯一有序对=UE LocalityLinks.AddUnique；入图在调用方）
                    localityLinks.insert({ index, closestindex[k] });
                    localityLinks.insert({ closestindex[k], index });
                }
            }
            
        }
    }
    if(!localityLinks.empty())
    {
        // 诊断（TOY_NANITE_LOCALITY=1）：补边后剩余连通块数（并查集副本上并上连边，不动原图）——
        // 块数仍很大=连边不足的直读指标。逐次切簇一行、量大（场景2000+行）→环境变量门控，默认静默
        if(const char* diagEnv = std::getenv("TOY_NANITE_LOCALITY"); !diagEnv || diagEnv[0] != '1')
            return localityLinks;
        std::vector<uint32_t> parents = graph.parents;
        auto root = [&parents](uint32_t x)
        {
            while(parents[x] != x) { parents[x] = parents[parents[x]]; x = parents[x]; }
            return x;
        };
        for(auto& link : localityLinks) parents[root(link.first)] = root(link.second);
        std::set<uint32_t> components;
        for(uint32_t t = 0; t < triangleSize; t++) components.insert(root(t));
        LOG_DEBUG("[NaniteLocalityLinks] tris %u, links %u, components %u\n",
            triangleSize, (uint32_t)localityLinks.size(), (uint32_t)components.size());
    }

    return localityLinks;

}

// 三角层封装（UE ClusterDAG.cpp:145 / Cluster.cpp:767）：元素=三角形、中心=三角心、归一化盒=被引用顶点的精确包围
std::set<std::pair<uint32_t, uint32_t>> BuildLocalityLinks(
    const std::shared_ptr<Mesh>& mesh,
    const std::vector<uint32_t>& groupIndexes,
    PartitionGraph& graph)
{
    auto& indices = mesh->index;
    auto& positions = mesh->position;
    uint32_t triangleSize = indices.size() / 3;
    if(triangleSize == 0) return {};

    Vec3 boundMin = positions[indices[0]], boundMax = positions[indices[0]];     // 精确min/max（BoundingBox::Merge带取整）
    for (auto& index : indices)
    {
        boundMin = boundMin.cwiseMin(positions[index]);
        boundMax = boundMax.cwiseMax(positions[index]);
    }

    std::vector<Vec3> centers(triangleSize);
    for(uint32_t i = 0; i < triangleSize; i++) centers[i] = GetTriangleCenter(i, mesh);
    return BuildLocalityLinksFromCenters(centers, boundMin, boundMax, groupIndexes, graph);
}


// step 1. 为一组三角面生成cluster////////////////////////////////////////////////////////////////

// 邻接键=纯位置（UE拓扑全程按位置：lod0三角邻接 ClusterDAG.cpp:40-70 FEdgeHash、簇间外边匹配
// :2旧"位置+法线+UV"键把硬边/UV缝/
// 属性片切成属性级孤岛（场景lod0=22019个属性级连通块 vs 位置级4496块）→簇/组配对跨不过缝，碎片网格
// 凑不拢、密封圆环覆盖不了缝两侧。RemapMesh 的焊接键（位置+法线+UV+标签）不动，
// wedge 仍分开=顶点属性正确性不受影响；同位置不同属性的两楔现在算"邻接"（UE同义）
uint32_t HashVertex(const std::shared_ptr<Mesh>& mesh, uint32_t index)
{
    return Hash(mesh->position[index]);
}

bool VertexEqual(const std::shared_ptr<Mesh>& mesh0, uint32_t index0, const std::shared_ptr<Mesh>& mesh1, uint32_t index1)
{
    return mesh0->position[index0] == mesh1->position[index1];
}

// 使用半边结构来构建模型的
// 半边邻接图和三角面邻接图
inline uint32_t Cycle3(uint32_t i) {
    uint32_t imod3 = i % 3;
    return i - imod3 + ((1 << imod3) & 3);
}
inline uint32_t Cycle3(uint32_t i, uint32_t ofs) {
    return i - i % 3 + (i + ofs) % 3;
}

// 边哈希，找到共享顶点且相反的边，代表两三角形相邻
void BuildEdgeGraph(
    const std::shared_ptr<Mesh>& mesh,
    PartitionGraph& edgeGraph) 
{
    auto& indices = mesh->index;
    auto& positions = mesh->position;
    uint32_t indexCount = indices.size();

    std::unordered_map<uint32_t, std::vector<uint32_t>> edgeHash;
    edgeGraph.Init(indexCount);

    for (uint32_t i = 0; i < indexCount; i++)
    {
        uint32_t v0 = HashVertex(mesh, indices[i]);
        uint32_t v1 = HashVertex(mesh, indices[Cycle3(i)]);
        edgeHash[Hash(v0, v1)].push_back(i);

        for (uint32_t j : edgeHash[Hash(v1, v0)])         //三角形的手性是一致的，则若查找到了共享顶点且相反的半边
        {                                                       //说明该边邻接着两个三角面，更新权重以将这两个边互相索引
            if(VertexEqual(mesh, indices[Cycle3(i)], mesh, indices[j]) &&
               VertexEqual(mesh, indices[i], mesh, indices[Cycle3(j)]))
            {
                edgeGraph.IncreaseEdgeCost(i, j, 1);
                edgeGraph.IncreaseEdgeCost(j, i, 1);
            }
        }
    }
}

// 根据半边的邻接构建三角形的邻接图，边权为1，当需要加入local时需要adjacency边权足够大
void BuildTriangleGraph(
    const PartitionGraph& edgeGraph,
    PartitionGraph& triangleGraph) 
{
    triangleGraph.Init(edgeGraph.graph.size() / 3);
    uint32_t index = 0;
    for (const auto& mp : edgeGraph.graph)
    {
        for (auto& pair : mp) 
        {
            triangleGraph.IncreaseEdgeCost(index / 3, pair.first / 3, 1);  //对于关联的负半边，根据索引找到对应的三角形，建立邻接
        }
        index++;
    }
}

void ClusterTriangles(
    const std::shared_ptr<Mesh>& mesh,
    const std::vector<uint32_t>& triangleLabels,
    std::vector<MeshClusterRef>& clusters)
{
    auto& indices = mesh->index;
    auto& positions = mesh->position;
    assert(triangleLabels.size() == indices.size() / 3);      // 账本与三角序对齐（调用方契约）

    PartitionGraph edgeGraph, triangleGraph;
    BuildEdgeGraph(mesh, edgeGraph);                       //构建边的邻接图
    BuildTriangleGraph(edgeGraph, triangleGraph);         //构建三角形的邻接图
    // UE同款（ClusterDAG.cpp:145）：拓扑邻接对硬边/UV缝/材质界全是孤岛——无此步METIS只按均衡分，
    // 同簇混入全场碎片（簇盒=场景级）。连边入图权1；惰性缩放：仅在产生了连边时才把共享边×(4*65)
    // （UE 260:1）——零连边的图逐字节同旧=单连通块模型的切簇结果不变
    const auto localityLinks = BuildLocalityLinks(mesh, triangleLabels, triangleGraph);
    if(!localityLinks.empty())
    {
        for(auto& edges : triangleGraph.graph)
            for(auto& edge : edges) edge.second *= 4 * 65;
        for(auto& link : localityLinks) triangleGraph.graph[link.first][link.second] += 1;
    }

    Partitioner partitioner;
    partitioner.Partition(triangleGraph, MeshCluster::CLUSTER_SIZE - 4, MeshCluster::CLUSTER_SIZE);

    // 根据划分结果构建clusters
    for (auto& range : partitioner.ranges)
    {
        uint32_t left = range.first;
        uint32_t right = range.second;

        MeshClusterRef cluster = std::make_shared<MeshCluster>();
        clusters.push_back(cluster);

        std::vector<uint32_t> subMeshIndex;
        for (uint32_t i = left; i < right; i++)
        {
            uint32_t triangleIndex = partitioner.nodeID[i];
            cluster->materialIndexes.push_back(triangleLabels[triangleIndex]);    // v2账本切片（随分区三角序）
            for (uint32_t k = 0; k < 3; k++)
            {
                uint32_t halfEdgeIndex = triangleIndex * 3 + k;
                uint32_t vertexIndex = indices[halfEdgeIndex];

                bool isExternal = false;
                for (auto& pair : edgeGraph.graph[halfEdgeIndex])
                {
                    uint32_t adjEdgeIndex = pair.first;

                    uint32_t adjTriangle = partitioner.sortTo[adjEdgeIndex / 3];       // sortTo[nodeID[i]] = i，反向映射，方便从变换后的三角形图查找未变换的半边图
                    if (adjTriangle < left || adjTriangle >= right)                         // 邻接三角形索引不在该聚类范围，说明此处为cluster边缘
                    {
                        isExternal = true;
                        break;
                    }
                }
                if (isExternal)
                {
                    cluster->externalEdges.push_back(subMeshIndex.size());
                }
                subMeshIndex.push_back(vertexIndex);
            }
        }
        cluster->mesh = std::make_shared<Mesh>(*mesh.get(), MergeOptions{.useVertexSubset = true, .vertexIndices = subMeshIndex});

        cluster->mipLevel = 0;
        cluster->lodError = 0;
        cluster->sphereBound = BoundingSphere(cluster->mesh->position);
        cluster->lodBound = cluster->sphereBound;
        cluster->boxBound = BoundingBox(cluster->mesh->aabb);
    }
}

// —— v2材质账本链（UE §5.5教义：材质=逐三角形标签，简化从不发明归属）——

// const Mesh&版顶点键（HashVertex/VertexEqual的引用重载转发了同款逻辑——刀K3后=纯位置，
// 配对判定与BuildEdgeGraph一致；Mesh::HasX非const成员已不需要判空分支）
static uint32_t HashVertexRef(const Mesh& mesh, uint32_t index)
{
    return Hash(mesh.position[index]);
}
static bool VertexEqualRef(const Mesh& m0, uint32_t i0, const Mesh& m1, uint32_t i1)
{
    return m0.position[i0] == m1.position[i1];
}

// 材质缝wedge化（简化器输入预处理）：多标签顶点按标签复制顶点（全通道）并重指索引，返回逐顶点标签列
// （此后每顶点标签唯一；标签不同的同位顶点在焊接键里不焊→meshopt seam对→简化期成双坍缩永不并合=缝锁定）。
// 步1（切割按Section=材质纯）恒空转——机制随步2整模型直切激活
static std::vector<uint32_t> SplitMaterialSeams(Mesh& mesh, const std::vector<uint32_t>& triLabels)
{
    const uint32_t vertexCount = (uint32_t)mesh.position.size();
    std::vector<uint32_t> vertexLabel(vertexCount, 0xFFFFFFFFu);
    std::vector<unsigned char> multi(vertexCount, 0);
    for(uint32_t t = 0; t < triLabels.size(); t++)
        for(uint32_t k = 0; k < 3; k++)
        {
            uint32_t v = mesh.index[t * 3 + k];
            if(vertexLabel[v] == 0xFFFFFFFFu) vertexLabel[v] = triLabels[t];
            else if(vertexLabel[v] != triLabels[t]) multi[v] = 1;
        }

    std::unordered_map<uint64_t, uint32_t> duplicate;         // (原顶点<<32)|标签 -> 新顶点号
    for(uint32_t t = 0; t < triLabels.size(); t++)
        for(uint32_t k = 0; k < 3; k++)
        {
            uint32_t v = mesh.index[t * 3 + k];
            if(!multi[v] || vertexLabel[v] == triLabels[t]) continue;   // 单标签或首见标签=原顶点保留
            const uint64_t key = (uint64_t(v) << 32) | triLabels[t];
            auto it = duplicate.find(key);
            if(it == duplicate.end())
            {
                const uint32_t nv = (uint32_t)mesh.position.size();
                mesh.position.push_back(mesh.position[v]);
                if(mesh.HasNormal())    mesh.normal.push_back(mesh.normal[v]);
                if(mesh.HasTangent())   mesh.tangent.push_back(mesh.tangent[v]);
                if(mesh.HasTexCoord())  mesh.texCoord.push_back(mesh.texCoord[v]);
                if(mesh.HasColor())     mesh.color.push_back(mesh.color[v]);
                vertexLabel.push_back(triLabels[t]);
                it = duplicate.emplace(key, nv).first;
            }
            mesh.index[t * 3 + k] = it->second;
        }
    return vertexLabel;
}

// 分裂part的外边重算（part局部半边号域）：半边按顶点键在原簇全三角域配对——
// 反向半边属原簇但不属本part（切割缝）或无反向半边（原簇外边）均为part外边（与edgeGraph检测同判定）
static void ComputePartExternalEdges(
    MeshCluster& part,
    const Mesh& sourceMesh,
    const std::vector<uint32_t>& partSourceTriangles,   // part局部三角 -> 源簇三角号
    const std::vector<unsigned char>& inPart)           // 源簇三角 -> 是否属本part
{
    part.externalEdges.clear();
    const auto& sIdx = sourceMesh.index;

    std::unordered_map<uint32_t, std::vector<uint32_t>> edgeHash;
    for(uint32_t h = 0; h < sIdx.size(); h++)
    {
        uint32_t hv0 = HashVertexRef(sourceMesh, sIdx[h]);
        uint32_t hv1 = HashVertexRef(sourceMesh, sIdx[Cycle3(h)]);
        edgeHash[Hash(hv0, hv1)].push_back(h);
    }
    for(uint32_t local = 0; local < partSourceTriangles.size(); local++)
        for(uint32_t k = 0; k < 3; k++)
        {
            const uint32_t h = partSourceTriangles[local] * 3 + k;
            uint32_t hv0 = HashVertexRef(sourceMesh, sIdx[h]);
            uint32_t hv1 = HashVertexRef(sourceMesh, sIdx[Cycle3(h)]);
            bool paired = false;
            auto it = edgeHash.find(Hash(hv1, hv0));
            if(it != edgeHash.end())
                for(uint32_t j : it->second)
                    if(inPart[j / 3] && VertexEqualRef(sourceMesh, sIdx[Cycle3(h)], sourceMesh, sIdx[j]) &&
                       VertexEqualRef(sourceMesh, sIdx[h], sourceMesh, sIdx[Cycle3(j)]))
                    { paired = true; break; }
            if(!paired) part.externalEdges.push_back(local * 3 + k);
        }
}

void MaterializeClusterRanges(std::vector<MeshClusterRef>& clusters, uint32_t begin, uint32_t end)
{
    for(uint32_t c = begin; c < end && c < clusters.size(); c++)
    {
        MeshCluster& cluster = *clusters[c];
        const uint32_t triCount = (uint32_t)cluster.materialIndexes.size();
        if(triCount == 0) continue;
        assert(cluster.mesh && cluster.mesh->index.size() == triCount * 3);   // FixSize前契约（真实三角域）

        // 连续性检查：runs==distinct即"同标签相邻"（排序后恒成立）——已连续=空转快路径（单材质常态）
        uint32_t runs = 1; bool contiguous = true;
        {
            uint32_t maxLabel = 0;
            for(uint32_t t = 0; t < triCount; t++) maxLabel = std::max(maxLabel, cluster.materialIndexes[t]);
            std::vector<unsigned char> seen(maxLabel + 1, 0);
            uint32_t distinct = 0;
            for(uint32_t t = 0; t < triCount; t++) { distinct += !seen[cluster.materialIndexes[t]]; seen[cluster.materialIndexes[t]] = 1; }
            for(uint32_t t = 1; t < triCount; t++) if(cluster.materialIndexes[t] != cluster.materialIndexes[t - 1]) runs++;
            contiguous = (runs == distinct);
        }
        if(contiguous) continue;

        // 稳定排序（标签为主键原序为次键）→ 重排index/账本/外边（UE BuildMaterialRanges语义：排序连续化，
        // 区间数=distinct材质数；v3页格式无条数上限——不为材质分簇[11-24用户裁定，UE同款：分裂在粗层每级重拆
        // =簇数膨胀+终止震荡]）
        std::vector<uint32_t> order(triCount);
        for(uint32_t t = 0; t < triCount; t++) order[t] = t;
        std::stable_sort(order.begin(), order.end(),
            [&](uint32_t a, uint32_t b) { return cluster.materialIndexes[a] < cluster.materialIndexes[b]; });

        std::vector<uint32_t> newIndex(triCount * 3), newLabels(triCount), newPos(triCount);
        for(uint32_t n = 0; n < triCount; n++)
        {
            const uint32_t t = order[n];
            newIndex[n * 3 + 0] = cluster.mesh->index[t * 3 + 0];
            newIndex[n * 3 + 1] = cluster.mesh->index[t * 3 + 1];
            newIndex[n * 3 + 2] = cluster.mesh->index[t * 3 + 2];
            newLabels[n] = cluster.materialIndexes[t];
            newPos[t] = n;
        }
        for(auto& e : cluster.externalEdges) e = newPos[e / 3] * 3 + e % 3;       // 外边半边号随排序重映射

        cluster.mesh->index = std::move(newIndex);
        cluster.materialIndexes = std::move(newLabels);
    }
}

// —— 顶点数超限拆簇（UE ConstrainClusters"Split clusters with too many verts"：NaniteEncodeConstrain.cpp:2——
// 碎片多的簇（如128个互不相连的小三角）顶点数可达3×128=384 > MAX_CLUSTER_VERTICES(256=CLAS设备上限)。
// 按三角区间对半拆：A原位顶替（簇下标不变=组children/parentClusters等既有引用全部仍有效），B追加并挂进
// 同一个以它为孩子的组（UE：ClusterGroups[ClusterB.GroupIndex].Children.Add）。对半后每份≤64三角≤192顶点，
// 一次即够（UE同）。须在FixSize前调用（真实三角域、无ghost）。externalEdges重算：A/B之间的切割缝成为双方外边
void ConstrainClusterVertices(std::vector<MeshClusterRef>& clusters, std::vector<MeshClusterGroup>& groups)
{
    std::vector<uint32_t> ownerGroup(clusters.size(), 0xFFFFFFFFu);       // 簇 → 以其为孩子的组
    for(uint32_t g = 0; g < groups.size(); g++)
        for(uint32_t c : groups[g].clusters) ownerGroup[c] = g;

    uint32_t splitCount = 0;
    const uint32_t numClusters = (uint32_t)clusters.size();
    for(uint32_t i = 0; i < numClusters; i++)
    {
        const MeshClusterRef source = clusters[i];
        const uint32_t numTriangles = (uint32_t)source->mesh->index.size() / 3;
        if(numTriangles == 0 || source->mesh->position.size() <= MeshCluster::MAX_CLUSTER_VERTICES) continue;
        assert(source->materialIndexes.size() == numTriangles);           // FixSize前契约

        auto buildPart = [&](uint32_t start, uint32_t count)
        {
            MeshClusterRef part = std::make_shared<MeshCluster>();
            const auto& srcIndex = source->mesh->index;
            std::vector<uint32_t> subIndex(srcIndex.begin() + start * 3, srcIndex.begin() + (start + count) * 3);
            part->mesh = std::make_shared<Mesh>(*source->mesh.get(), MergeOptions{.useVertexSubset = true, .vertexIndices = subIndex});
            part->materialIndexes.assign(source->materialIndexes.begin() + start, source->materialIndexes.begin() + start + count);

            std::vector<uint32_t> partTriangles(count);                   // part局部三角 → 源簇三角号
            std::vector<unsigned char> inPart(numTriangles, 0);
            for(uint32_t t = 0; t < count; t++) { partTriangles[t] = start + t; inPart[start + t] = 1; }
            ComputePartExternalEdges(*part, *source->mesh, partTriangles, inPart);

            part->mipLevel = source->mipLevel;
            part->groupID = source->groupID;
            part->lodBound = source->lodBound;
            part->lodError = source->lodError;
            part->sphereBound = BoundingSphere(part->mesh->position);
            part->boxBound = BoundingBox(part->mesh->aabb);
            return part;
        };

        const uint32_t numTrianglesA = numTriangles / 2;
        MeshClusterRef clusterB = buildPart(numTrianglesA, numTriangles - numTrianglesA);
        clusters[i] = buildPart(0, numTrianglesA);

        const uint32_t newIndex = (uint32_t)clusters.size();
        const uint32_t owner = ownerGroup[i];
        clusters.push_back(clusterB);
        ownerGroup.push_back(owner);
        if(owner != 0xFFFFFFFFu) groups[owner].clusters.push_back(newIndex);
        splitCount++;
    }
    if(splitCount)
        LOG_DEBUG("[NaniteConstrain] split %u clusters exceeding %u vertices\n", splitCount, (uint32_t)MeshCluster::MAX_CLUSTER_VERTICES);
}

// step 2. 聚类cluster为cluster group////////////////////////////////////////////////////////////////

void BuildClustersEdgeGraph(
    std::vector<MeshClusterRef> clusters,
    const std::vector<std::pair<uint32_t, uint32_t>>& externalEdges,
    PartitionGraph& edgeGraph) 
{
    std::unordered_map<uint32_t, std::vector<uint32_t>> edgeHash;
    edgeGraph.Init(externalEdges.size());

    uint32_t i = 0;
    for (auto& pair : externalEdges) 
    {
        uint32_t clusterID = pair.first;
        uint32_t originEdgeID = pair.second;

        auto& indices = clusters[clusterID]->mesh->index;

        uint32_t v0 = HashVertex(clusters[clusterID]->mesh, indices[originEdgeID]);
        uint32_t v1 = HashVertex(clusters[clusterID]->mesh, indices[Cycle3(originEdgeID)]);
        edgeHash[Hash(v0, v1)].push_back(i);

        for (uint32_t j : edgeHash[Hash(v1, v0)])     // 和BuildEdgeGraph中基本一致，只是需要额外通过cluster索引原边界半边的信息
        {
            auto& pair1 = externalEdges[j];

            uint32_t otherClusterID = pair1.first;
            uint32_t otherOriginEdgeID = pair1.second;

            auto& indices1 = clusters[otherClusterID]->mesh->index;

            if(VertexEqual(clusters[clusterID]->mesh, indices[Cycle3(originEdgeID)], clusters[otherClusterID]->mesh, indices1[otherOriginEdgeID]) &&
               VertexEqual(clusters[clusterID]->mesh, indices[originEdgeID], clusters[otherClusterID]->mesh, indices1[Cycle3(otherOriginEdgeID)]))
            {
                edgeGraph.IncreaseEdgeCost(i, j, 1);
                edgeGraph.IncreaseEdgeCost(j, i, 1);
            }
        }
        i++;
    }
}

void BuildClustersGraph(
    const PartitionGraph& edgeGraph,
    const std::vector<uint32_t>& mp,
    uint32_t numCluster,
    PartitionGraph& graph) 
{
    graph.Init(numCluster);
    uint32_t index = 0;
    for (const auto& emp : edgeGraph.graph)
    {
        for (auto& pair : emp) 
        {
            graph.IncreaseEdgeCost(mp[index], mp[pair.first], 1);   // 和BuildTriangleGraph中基本一致，也是找关联半边建立邻接
        }
        index++;
    }
}

void GroupClusters(
    std::vector<MeshClusterRef>& clusters,
    uint32_t offset,
    uint32_t numCluster,
    std::vector<MeshClusterGroup>& clusterGroups,
    uint32_t mipLevel)
{
    std::vector<MeshClusterRef> subClusters;
    for (int i = 0; i < numCluster; i++) subClusters.push_back(clusters[offset + i]);

    // 取出每个cluster的边界，并建立边id到簇id的映射
    std::vector<uint32_t> mp;                               // 合并后各边界半边的索引到其cluster的索引
    std::vector<uint32_t> mp1;                              // cluster到其首个合并后边界半边的索引偏移
    std::vector<std::pair<uint32_t, uint32_t>> externalEdges;   // 合并后各边界半边的索引到其cluster的索引和其在cluster内的原索引
    uint32_t i = 0;
    for (auto& cluster : subClusters)
    {
        assert(cluster->mipLevel == mipLevel);
        mp1.push_back(mp.size());
        for (uint32_t halfEdge : cluster->externalEdges) 
        {
            externalEdges.push_back({ i, halfEdge });
            mp.push_back(i);
        }
        i++;
    }

    PartitionGraph edgeGraph, graph;
    BuildClustersEdgeGraph(subClusters, externalEdges, edgeGraph);
    BuildClustersGraph(edgeGraph, mp, numCluster, graph);

    // 簇→组层的locality links（UE GroupTriangleClusters：ClusterDAG.cpp:410，与三角层同一个函数；元素=簇、中心=簇盒心、
    // 不设分组限制）。不共用边界边的簇（装着独立小物件、或只靠邻近边聚拢的父簇）在邻接图里是孤立点——无此步METIS
    // 只按数量均衡分组=组横跨整个场景→简化产物摊开→上一层更散（场景实测mip0..6孤立簇28%→100%）
    std::vector<Vec3> centers(numCluster);
    Vec3 boundMin = Vec3::Constant(3.402823466e+38F), boundMax = Vec3::Constant(-3.402823466e+38F);
    for(uint32_t c = 0; c < numCluster; c++)
    {
        const BoundingBox& b = clusters[offset + c]->boxBound;
        centers[c] = (b.minBound + b.maxBound) * 0.5f;
        boundMin = boundMin.cwiseMin(b.minBound);
        boundMax = boundMax.cwiseMax(b.maxBound);
    }
    const auto localityLinks = BuildLocalityLinksFromCenters(centers, boundMin, boundMax, std::vector<uint32_t>(numCluster, 0), graph);
    if(!localityLinks.empty())
    {
        // 边权比=UE（ClusterDAG.cpp:4：共享边 NumSharedEdges*(bSiblings?12:16)+4、locality边1；惰性缩放同三角层
        // ——bSiblings=两簇同生于上一层的同一个组（groupID生成组烙印，叶子~0u恒非兄弟=第0层全16，UE同形：叶子MAX_uint32）
        // ——零连边时图逐字节同旧
        for(uint32_t node = 0; node < graph.graph.size(); node++)
            for(auto& edge : graph.graph[node])
            {
                const bool bSiblings = clusters[offset + node]->groupID != ~0u
                                    && clusters[offset + node]->groupID == clusters[offset + edge.first]->groupID;
                edge.second = edge.second * (bSiblings ? 12 : 16) + 4;
            }
        for(auto& link : localityLinks) graph.graph[link.first][link.second] += 1;
    }

    Partitioner partitioner;
    // v2[28,32]紧包装→[8,32]局部性优先（数量是预算不是目标；组界=密封圆环+
    // 未来共享单位，局部性优先边界短；MinGroupSize=8防二分碎片；整层≤32→单组=根在VirtualMesh::Build既有）
    partitioner.Partition(graph, MIN_CLUSTER_GROUP_SIZE, MeshClusterGroup::GROUP_SIZE);

    for (auto& range : partitioner.ranges)
    {
        uint32_t left = range.first;
        uint32_t right = range.second;

        MeshClusterGroup group = {};                    // 值语义：先填满再move入表（组无共享所有权）
        group.mipLevel = mipLevel;
        const uint32_t groupIndex = (uint32_t)clusterGroups.size();

        for (uint32_t i = left; i < right; i++)
        {
            uint32_t clusterID = partitioner.nodeID[i];
            clusters[clusterID + offset]->groupID = groupIndex;
            group.clusters.push_back(clusterID + offset);
            for (uint32_t halfEdgeIndex = mp1[clusterID]; halfEdgeIndex < mp.size() && mp[halfEdgeIndex] == clusterID; halfEdgeIndex++)
            {
                bool isExternal = false;
                for (auto& pair : edgeGraph.graph[halfEdgeIndex])
                {
                    uint32_t adjEdge = pair.first;
                    uint32_t adjCluster = partitioner.sortTo[mp[adjEdge]];

                    if (adjCluster < left || adjCluster >= right)
                    {
                        isExternal = true;
                        break;
                    }
                }
                if (isExternal)
                {
                    uint32_t e = externalEdges[halfEdgeIndex].second;
                    group.externalEdges.push_back({ clusterID + offset, e });
                }
            }
        }
        clusterGroups.push_back(std::move(group));
    }
}

// step 3. 简化cluster group为新的一组三角面，并继续创建cluster////////////////////////////////////////////////////////////////

// ——CPU检测台：密封验证基建——
// 位置键=3×float位模式的FNV-1a(64bit)——锁顶点不参与位置解，简化前后两侧逐位相同；哈希仅检测用
static uint64_t SealHashPosition(const Vec3& p)
{
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&p);
    uint64_t hash = 14695981039346656037ull;
    for(uint32_t i = 0; i < sizeof(Vec3); i++) { hash ^= bytes[i]; hash *= 1099511628211ull; }
    return hash;
}

// 收集mesh的拓扑border边（位置配对无反向半边者），以无序位置对（规范序）返回。
// 键=位置位模式哈希：组外边界圆环在简化前后均以同一位模式出现（LockBorder锁死）——边集不一致即裂纹/开洞
static void CollectBorderEdgeKeys(
    const Mesh& mesh,
    std::set<std::pair<uint64_t, uint64_t>>& edgeKeys)
{
    auto& indices = mesh.index;
    auto& positions = mesh.position;

    std::unordered_map<uint64_t, std::vector<uint32_t>> edgeHash;   // 正向位置对哈希 -> 半边列表
    for(uint32_t i = 0; i < indices.size(); i++)
    {
        uint64_t h0 = SealHashPosition(positions[indices[i]]);
        uint64_t h1 = SealHashPosition(positions[indices[Cycle3(i)]]);
        edgeHash[h0 ^ (h1 * 1099511628211ull)].push_back(i);
    }
    for(uint32_t i = 0; i < indices.size(); i++)
    {
        uint64_t h0 = SealHashPosition(positions[indices[i]]);
        uint64_t h1 = SealHashPosition(positions[indices[Cycle3(i)]]);
        bool paired = false;
        auto it = edgeHash.find(h1 ^ (h0 * 1099511628211ull));
        if(it != edgeHash.end())
        {
            for(uint32_t j : it->second)
            {
                // 哈希命中后做位级复核：j须为i的反向半边（j.second==i.first 且 j.first==i.second）
                if(!memcmp(&positions[indices[i]], &positions[indices[Cycle3(j)]], sizeof(Vec3)) &&
                   !memcmp(&positions[indices[Cycle3(i)]], &positions[indices[j]], sizeof(Vec3)))
                {
                    paired = true;
                    break;
                }
            }
        }
        if(!paired) edgeKeys.insert(h0 < h1 ? std::make_pair(h0, h1) : std::make_pair(h1, h0));
    }
}

// 层组外边表——[offset, offset+numCluster) 全部簇的border边键（位置对）→ 拥有者簇列表。
// 组简化时以"本组border边 ∩ 组外簇border边"=组外边（圆环）作锁集合与密封口径（见 BuildParentClusters）。
// 焊接只会成对消边：本组border边必来自某成员簇的border边 → 组border ⊆ 本层成员簇border并集，查表必有主
void BuildLevelBorderTable(
    const std::vector<MeshClusterRef>& clusters,
    uint32_t offset,
    uint32_t numCluster,
    BorderKeyTable& table)
{
    table.clear();
    std::set<std::pair<uint64_t, uint64_t>> keys;
    const uint32_t end = std::min(offset + numCluster, (uint32_t)clusters.size());
    for(uint32_t c = offset; c < end; c++)
    {
        keys.clear();
        CollectBorderEdgeKeys(*clusters[c]->mesh, keys);
        for(auto& k : keys) table[k].push_back(c);
    }
}

// 拓扑border顶点收集（焊接后索引级，B''软边界模式用）：有向边(a,b)无反向(b,a)者=border边，两端顶点置位。
// 注：RemapMesh按位置+UV+法线焊接→UV缝顶点未并→此法会把缝顶点也计入（对Priority软锚无害=更保守，仅计数偏大）
static uint32_t CollectBorderVertices(const Mesh& mesh, std::vector<unsigned char>& flags)
{
    std::unordered_set<uint64_t> halfEdges;
    halfEdges.reserve(mesh.index.size());
    for(uint32_t i = 0; i < mesh.index.size(); i++)
        halfEdges.insert((uint64_t(mesh.index[i]) << 32) | mesh.index[Cycle3(i)]);

    uint32_t count = 0;
    for(uint32_t i = 0; i < mesh.index.size(); i++)
    {
        const uint32_t v0 = mesh.index[i], v1 = mesh.index[Cycle3(i)];
        if(v0 == v1) continue;                                                        // 退化自环
        if(halfEdges.find((uint64_t(v1) << 32) | v0) != halfEdges.end()) continue;    // 有反向=内部边
        if(!flags[v0]) { flags[v0] = 1; count++; }
        if(!flags[v1]) { flags[v1] = 1; count++; }
    }
    return count;
}

// 圆环丢边计数（组外边在简化后border键里还剩多少丢失）
static uint32_t RingMissingCount(const std::set<std::pair<uint64_t, uint64_t>>& ringKeys, const Mesh& simplified)
{
    std::set<std::pair<uint64_t, uint64_t>> borderKeys;
    CollectBorderEdgeKeys(simplified, borderKeys);
    uint32_t missing = 0;
    for(auto& k : ringKeys) if(borderKeys.find(k) == borderKeys.end()) missing++;
    return missing;
}

// 把"踩在圆环边上的三角形"的三个顶点全锁。
// 必要性：圆环三角形 (P,Q,R) 的对顶点 R 只剩1~2个三角形时
// （碎片网格常态），R 被归类为 Kind_Border/Locked 之外的可坍缩种类，坍进环点 P 会把 (P,Q,R) 做零面积
// 清理删掉（simplifier.cpp remapIndexBuffer）→唯一的圆环边凭空消失=豁口。三顶点全锁=圆环三角形不可能
// 被任何坍缩波及。旧 LockBorder 把这类顶点也锁死所以从不发生；UE 无此拦截（只保端点不动的近似）
static void BuildBandLock(
    const Mesh& merged,
    const std::set<std::pair<uint64_t, uint64_t>>& ringKeys,
    std::vector<unsigned char>& flags)
{
    flags.assign(merged.position.size(), 0);
    std::unordered_set<uint64_t> bandPos;
    for(size_t i = 0; i < merged.index.size(); i += 3)
    {
        const uint64_t h[3] = { SealHashPosition(merged.position[merged.index[i]]),
                                SealHashPosition(merged.position[merged.index[i + 1]]),
                                SealHashPosition(merged.position[merged.index[i + 2]]) };
        bool onRing = false;
        for(int e = 0; e < 3 && !onRing; e++)
        {
            const uint64_t a = h[e], b = h[(e + 1) % 3];
            if(ringKeys.count(a < b ? std::make_pair(a, b) : std::make_pair(b, a))) onRing = true;
        }
        if(onRing) for(int c = 0; c < 3; c++) bandPos.insert(h[c]);
    }
    for(uint32_t v = 0; v < (uint32_t)merged.position.size(); v++)
        if(bandPos.count(SealHashPosition(merged.position[v]))) flags[v] = meshopt_SimplifyVertex_Lock;
}

// 孤岛剪除（UE简化器对不连通碎片的处置直译，MeshSimplify.cpp:5：
// UE里"删光一个不连通块"的坍缩 Error=该块自身大小（bLimitErrorToSurfaceArea默认开）→ 误差预算内的小块
// 自然消失，达不了目标数时继续按代价从小到大删（:10
// 不用 meshopt_SimplifyPrune：它不看顶点锁，含圆环顶点的块会被整块删掉=开洞；且与target_error耦合
// （收尾循环一路删到error_limit），配1e50会把整组删空。这里只剪"不含锁顶点且非主体（三角形最多的块）"：
// 半径<=当前error=白删（不抬误差），之后仅为达标继续删并把error抬到被删块最大半径（lodError语义=
// "这块几何在粗层消失"所需分辨率，单调性保持：父lodError>=任何被删块半径）
static uint32_t PruneSmallIslands(Mesh& mesh, const std::vector<unsigned char>& lock, size_t targetIndexCount, float& error)
{
    const uint32_t n = (uint32_t)mesh.position.size();
    if(n == 0 || mesh.index.empty() || mesh.index.size() / 3 <= targetIndexCount / 3) return 0;

    // 连通块（位置并查集+索引邻接）：同位置楔并一点，跨块剪除才按视觉块算
    std::vector<uint32_t> parent(n);
    for(uint32_t v = 0; v < n; v++) parent[v] = v;
    auto find = [&parent](uint32_t x) { while(parent[x] != x) { parent[x] = parent[parent[x]]; x = parent[x]; } return x; };
    auto unite = [&parent, &find](uint32_t a, uint32_t b) { a = find(a); b = find(b); if(a != b) parent[a] = b; };
    {
        std::unordered_map<uint64_t, uint32_t> firstAtPos;
        firstAtPos.reserve(n * 2);
        for(uint32_t v = 0; v < n; v++)
        {
            auto r = firstAtPos.emplace(SealHashPosition(mesh.position[v]), v);
            if(!r.second) unite(v, r.first->second);
        }
    }
    for(size_t i = 0; i < mesh.index.size(); i++)
        if(i % 3) unite(mesh.index[i - 1], mesh.index[i]);

    std::unordered_map<uint32_t, uint32_t> slotCount;                     // 根 -> 顶点槽位数
    std::unordered_map<uint32_t, Vec3> posSum;                            // 根 -> 位置和
    std::unordered_map<uint32_t, unsigned char> hasLock;                  // 根 -> 含锁顶点
    std::unordered_map<uint32_t, uint32_t> triCount;                      // 根 -> 三角形数（按首角）
    for(uint32_t v = 0; v < n; v++)
    {
        const uint32_t r = find(v);
        slotCount[r]++;
        posSum[r] += mesh.position[v];
        hasLock[r] = (unsigned char)(hasLock[r] | (lock[v] ? 1 : 0));
    }
    for(size_t i = 0; i < mesh.index.size(); i += 3) triCount[find(mesh.index[i])]++;

    // 主体=三角形最多的块，永不剪（UE里块被删光的代价=自身大小，坍缩误差<=受影响面积→最大块总是
    // 最后才轮到、那时早已达标；meshopt误差无此上限，不设这条会把整组删空）
    uint32_t mainRoot = 0xFFFFFFFFu;
    for(auto& kv : triCount)
        if(mainRoot == 0xFFFFFFFFu || kv.second > triCount[mainRoot]) mainRoot = kv.first;

    std::unordered_map<uint32_t, float> radius2;
    for(uint32_t v = 0; v < n; v++)
    {
        const uint32_t r = find(v);
        const Vec3 d = mesh.position[v] - posSum[r] / float(slotCount[r]);
        auto it = radius2.emplace(r, 0.f);
        it.first->second = std::max(it.first->second, d.squaredNorm());
    }

    struct Island { uint32_t root; float radius; };
    std::vector<Island> islands;
    for(auto& kv : triCount)
        if(!hasLock[kv.first] && kv.first != mainRoot)
            islands.push_back({kv.first, std::sqrt(radius2[kv.first])});
    std::sort(islands.begin(), islands.end(), [](const Island& a, const Island& b) { return a.radius < b.radius; });

    float paid = error;
    std::unordered_set<uint32_t> removed;
    size_t keptTris = mesh.index.size() / 3;
    for(auto& island : islands)
    {
        // 半径<=当前误差=免费（UE：删光块的代价计入Error，误差预算已覆盖它）；目标未达时付费继续删
        if(island.radius > paid && keptTris <= targetIndexCount / 3) break;
        removed.insert(island.root);
        keptTris -= triCount[island.root];
        paid = std::max(paid, island.radius);
    }
    if(removed.empty()) return 0;

    size_t write = 0;
    for(size_t i = 0; i < mesh.index.size(); i += 3)
    {
        if(removed.count(find(mesh.index[i]))) continue;
        for(int k = 0; k < 3; k++) mesh.index[write + k] = mesh.index[i + k];
        write += 3;
    }
    mesh.index.resize(write);
    error = paid;
    return (uint32_t)removed.size();
}

// 密封检测（逐组，加载期恒跑）：①组外边（圆环，ringKeys=组border∩组外簇border）在父网格逐位保真
// ——Vertex_Lock+带锁重试应保证零丢失，仍丢=真裂纹/开洞，当场报警；②简化输出三角形无退化。
// 软边quadric MeshSimplify.cpp:1——它们随简化
// 移动/产生新border是预期行为，不再计入密封口径（旧"border边集逐位相等"口径随LockBorder一并退役）
static void VerifyGroupSeal(
    uint32_t mipLevel,
    const std::set<std::pair<uint64_t, uint64_t>>& ringKeys,
    const Mesh& simplified,
    bool softBorder = false)
{
    std::set<std::pair<uint64_t, uint64_t>> borderKeys;
    CollectBorderEdgeKeys(simplified, borderKeys);

    uint32_t missing = 0;                   // 圆环边在父网格丢失（开洞/裂纹）
    for(auto& key : ringKeys) if(borderKeys.find(key) == borderKeys.end()) missing++;
    if(missing > 0)
    {
        if(softBorder)
            LOG_DEBUG("[NaniteSeal] level[%d] soft-border deviation (B'' expected): ring %d -> missing %d",
                mipLevel + 1, (uint32_t)ringKeys.size(), missing);
        else
            LOG_DEBUG("[NaniteSeal] level[%d] seal broken: ring edges %d -> missing %d",
                mipLevel + 1, (uint32_t)ringKeys.size(), missing);
    }

    uint32_t degenerate = 0;
    for(uint32_t i = 0; i < simplified.index.size(); i += 3)
    {
        uint32_t v0 = simplified.index[i], v1 = simplified.index[i + 1], v2 = simplified.index[i + 2];
        if(v0 >= simplified.position.size() || v1 >= simplified.position.size() || v2 >= simplified.position.size() ||
           v0 == v1 || v0 == v2 || v1 == v2) degenerate++;
    }
    if(degenerate > 0)
        LOG_DEBUG("[NaniteSeal] level[%d] simplified mesh has %d degenerate/out-of-domain triangles", mipLevel + 1, degenerate);
}

void BuildParentClusters(
    MeshClusterGroup& clusterGroup,
    std::vector<MeshClusterRef>& clusters,
    const BorderKeyTable& levelBorders,
    uint32_t groupIndex)
{
    // 收集子cluster信息
    std::vector<BoundingSphere> lodBound;
    float parentLodError = 0;
    MeshRef tempMesh = std::make_shared<Mesh>();
    std::vector<uint32_t> mergedTriLabels;                          // v2账本拼接（Merge三角序=子簇拼接序）
    for(auto& clusterID : clusterGroup.clusters)
    {
        auto& cluster = clusters[clusterID];

        lodBound.push_back(cluster->lodBound);
        parentLodError = std::max(parentLodError, cluster->lodError); //强制父节点的error大于等于子节点
        tempMesh->Merge(*cluster->mesh.get());
        mergedTriLabels.insert(mergedTriLabels.end(), cluster->materialIndexes.begin(), cluster->materialIndexes.end());
    }
    assert(mergedTriLabels.size() == tempMesh->index.size() / 3);   // 账本与合并网格三角序对齐

    // v2材质缝wedge化（多标签顶点按标签复制）——此后标签不同的同位顶点在简化器里永不并合
    // （输出索引留原顶点号域+finalize原位写回→标签零运输直查）
    std::vector<uint32_t> vertexLabels = SplitMaterialSeams(*tempMesh, mergedTriLabels);
    // v2BoundingSphere(vector)=Ritter近似球不保证覆盖输入（构造器连验证assert都注释着），
    // 而"父lodBound覆盖子lodBound"是本函数注释声称的构造性不变式（树包含检测台当场抓破缺）。
    // 换质心+最远点并集球——数学保证覆盖全部子球
    Vec3 parentLodCenter = Vec3::Zero();
    for(auto& s : lodBound) parentLodCenter += s.center;
    if(!lodBound.empty()) parentLodCenter /= float(lodBound.size());
    float parentLodRadius = 0;
    for(auto& s : lodBound)
        parentLodRadius = std::max(parentLodRadius, (s.center - parentLodCenter).norm() + s.radius);
    BoundingSphere parentLodBound = BoundingSphere(parentLodCenter, parentLodRadius);

    // 简化网格
    MeshOptimizor::RemapMesh(tempMesh, &vertexLabels);  //子cluster各组还有重复的顶点要去除
    uint32_t prevIndexSize = tempMesh->index.size();
    // 标签恢复器：顶点号跨简化稳定→逐三角标签=vertexLabels[索引首角]直查（同标签坍缩保证三角一致）
    auto labelsFromMesh = [&vertexLabels](const Mesh& m)
    {
        std::vector<uint32_t> labels(m.index.size() / 3);
        for(uint32_t t = 0; t < labels.size(); t++) labels[t] = vertexLabels[m.index[t * 3]];
        return labels;
    };

    // 圆环=组外边集合（不依赖group->externalEdges记账，自推导）。本组（焊接后）border边里，
    // "层内组外簇"也拥有的=组间共享边（UE ExternalEdges）——只锁它们；组内UV缝/硬边/碎片边/开放边不锁
    // （UE里是软边quadric；旧LockBorder连它们一起锁→平直着色/多缝/碎片网格成片死端，
    // 根组/顶层组（全层只此一组）圆环为空=自由简化，恒收敛到单根（UE ReduceMesh同理）
    std::set<std::pair<uint64_t, uint64_t>> ringKeys;
    {
        std::set<std::pair<uint64_t, uint64_t>> groupBorderKeys;
        CollectBorderEdgeKeys(*tempMesh, groupBorderKeys);
        std::set<uint32_t> inGroup(clusterGroup.clusters.begin(), clusterGroup.clusters.end());
        for(auto& key : groupBorderKeys)
        {
            auto it = levelBorders.find(key);
            if(it == levelBorders.end()) continue;
            bool outside = false;
            for(uint32_t c : it->second) if(!inGroup.count(c)) { outside = true; break; }
            if(outside) ringKeys.insert(key);
        }
    }

    // 圆环顶点锁（位置哈希→该位置全部楔）：meshopt_SimplifyVertex_Lock=位置与属性都不写回
    // （finalizeVertices对外部锁顶点跳过写回）。旧LockBorder只保位置、属性照常重算→相邻组各自更新
    // →下层按位置+属性焊接失败→缝逐层累积=顶层死端根因
    std::vector<unsigned char> ringLock(tempMesh->position.size(), 0);
    {
        std::unordered_set<uint64_t> ringPos;
        for(auto& k : ringKeys) { ringPos.insert(k.first); ringPos.insert(k.second); }
        for(uint32_t v = 0; v < tempMesh->position.size(); v++)
            if(ringPos.count(SealHashPosition(tempMesh->position[v])))
                ringLock[v] = meshopt_SimplifyVertex_Lock;
    }

    // v2UE基准压缩比=每层~2:1（NumParents=ceil(Σtri,256)+TargetClusterSize=126，GetMaxParents/
    // ReduceGroup:9+ ★SplitCluster回退梯子（ClusterDAG.cpp:8：
    // 分区数>numParents→targetClusterSize-=2且从原始merged重新简化（UE：continuing会搞坏ExternalEdges/LODError），
    // 到64耗尽。UE耗尽=0父簇死端（其简化器软约束quadric恒有前进，死端结构性不发生）；meshopt=绝对顶点锁，
    // 卡死组真实存在→①首轮简化纹丝不动(>90%)=绝对卡死直接死端（梯子救不了，旧early-out语义）；
    // ②梯子耗尽仍超分区=接受分区结果（DAG不断链），但父簇数≥children数=无局部收缩→死端
    // （VirtualMesh层循环终止依赖死端形态：该组区域止步于本层表示）
    const uint32_t groupTriangles = prevIndexSize / 3;
    const uint32_t numParents = (groupTriangles + 255) / 256;
    const Mesh mergedRaw = *tempMesh.get();      // 梯子每轮的干净起点（焊接后、简化前快照）

    uint32_t targetClusterSize = 126;
    float error = 0;
    bool hardStuck = false;
    uint32_t hardAttempts = 0;
    bool singleParent = false;        // UE SplitCluster首分支（ClusterDAG.cpp:8直译：≤128三角=单父簇直出
    std::vector<MeshClusterRef> parentClusters;
    std::vector<unsigned char> bandLock;    // 刀K带锁重试锁集合（首轮圆环丢边时惰性构造）
    for(int ringPass = 0;; ringPass++)      // 刀K：pass 0=圆环锁；圆环丢边→pass 1=带锁（三顶点全锁）重来一遍
    {                                       // for体=梯子+圆环重试判定
    while(true)
    {
        const size_t targetIndexCount = std::min<size_t>(size_t(numParents) * targetClusterSize * 3, prevIndexSize);
        const std::vector<unsigned char>& passLock = ringPass == 0 ? ringLock : bandLock;
        // Permissive：放开meshopt"位置≥3属性片→Kind_Locked"硬规则（UE简化器无此规则）——平直着色/多缝
        // 网格不放开会把整组锁死；放开后该类顶点按Complex整体坍缩（所有楔一起动，属性缝不破）
        error = MeshOptimizor::SimplifyMeshUpdate(tempMesh, targetIndexCount, 1e50, &passLock, /*lockBorder=*/false, meshopt_SimplifyPermissive);
        hardAttempts++;
        PruneSmallIslands(*tempMesh, passLock, targetIndexCount, error);
        // 简化后≤CLUSTER_SIZE(128)三角=整包单父簇，
        // 不走任何分区——簇=三角桶不要求连通，孤岛允许同住一簇=层级收缩的结构保证（UE对孤岛终局的免疫机制；
        // 旧路径孤岛各成range→孤岛数=簇数下限→"到1簇"不可达→level[9207+]死循环）
        if((uint32_t)(tempMesh->index.size() / 3) <= MeshCluster::CLUSTER_SIZE)
        {
            singleParent = true;
            break;
        }
        if((uint64_t)tempMesh->index.size() * 10 > (uint64_t)prevIndexSize * 9)
        {
            hardStuck = true;                                             // 首轮纹丝不动（每轮都从mergedRaw重来，同果）
            break;
        }
        MeshRef parentMesh = std::make_shared<Mesh>(*tempMesh.get(), MergeOptions{.useVertexSubset = true, .vertexIndices = tempMesh->index});
        ClusterTriangles(parentMesh, labelsFromMesh(*tempMesh), parentClusters);
        if(parentClusters.size() <= numParents) break;                    // SplitCluster接受形态（含单簇快路径）
        // meshopt高强度坍缩会把内部打散成孤岛，
        // 每孤岛自成range→parents超numParents——这不是"网格太大"（UE retry缩目标的语义前提），
        // 缩目标只会打散得更狠（螺旋：1260tris/12range→640tris/258range）。tris在容量内即接受孤岛分区。
        if((uint64_t)tempMesh->index.size() / 3 <= (uint64_t)numParents * 126) break;
        if(targetClusterSize <= MeshCluster::CLUSTER_SIZE / 2) break;     // 梯子耗尽（真超容且缩不动）
        targetClusterSize -= 2;
        *tempMesh.get() = mergedRaw;                                      // 从原始merged重简化
    }

    // 圆环校验不过→给圆环三角形三顶点全锁重来一遍（豁口机理见 BuildBandLock）。
    // 第二遍三顶点全锁=圆环三角形不可波及，恒密封
    if(ringPass == 0 && RingMissingCount(ringKeys, *tempMesh) > 0)
    {
        if(bandLock.empty()) BuildBandLock(mergedRaw, ringKeys, bandLock);
        *tempMesh.get() = mergedRaw;
        parentClusters.clear();
        targetClusterSize = 126; error = 0; hardStuck = false; hardAttempts = 0; singleParent = false;
        continue;                                                     // ringPass++→1=带锁重试（仅一次，重试后恒密封）
    }
    break;                                                            // 圆环密封（或已带锁重试过）
    }

    bool softBorder = false;
    if(!singleParent && (hardStuck || parentClusters.size() >= clusterGroup.clusters.size()))
    {
        // 硬锁绝境组最后一试——去LockBorder+边界顶点Priority软锚。
        // meshopt v1.2源码实证：Priority=位置正则点quadric权重1e-7→1.0（10^7倍弹簧且参与落点求解），
        // Kind_Border×Border坍缩转合法（环可缩）=UE LockPenalty=1e8逃生门的两遍逼近。
        // 正常组不受影响（本块只在硬锁死端时进入），仅绝境组密封从位级降为软退化。
        *tempMesh.get() = mergedRaw;
        parentClusters.clear();
        std::vector<unsigned char> softLock(tempMesh->position.size(), 0);
        CollectBorderVertices(*tempMesh.get(), softLock);
        for(auto& f : softLock) if(f) f = meshopt_SimplifyVertex_Priority;
        const size_t softTarget = std::min<size_t>(size_t(numParents) * 126 * 3, prevIndexSize);
        error = MeshOptimizor::SimplifyMeshUpdate(tempMesh, softTarget, 1e50, &softLock, /*lockBorder=*/false);
        MeshRef parentMesh = std::make_shared<Mesh>(*tempMesh.get(), MergeOptions{.useVertexSubset = true, .vertexIndices = tempMesh->index});
        ClusterTriangles(parentMesh, labelsFromMesh(*tempMesh), parentClusters);
        softBorder = true;

        if(parentClusters.size() >= clusterGroup.clusters.size())
        {
            // 软边界仍无局部收缩：真死端（该区域止步于本层表示，2d前fork再议）
            clusterGroup.lodBound = parentLodBound;
            clusterGroup.parentLodError = parentLodError;
            return;
        }
    }
    parentLodError = std::max(parentLodError, error);   // 线性世界单位，勿再开方（旧sqrt=双重开方bug已除）

    // 切线重算：简化产出的新位置/法线/UV上全量mikktspace（"简化器产出新位置/法线/UV"的切线半边）
    // 梯子内的ClusterTriangles只当分区计数探针——正式父簇在切线重算后重建（分区确定性=同输入同果，
    // 否则簇会拿到简化前的陈旧切线）
    if(tempMesh->HasPosition() && tempMesh->HasNormal() && tempMesh->HasTexCoord() && !tempMesh->index.empty())
    {
        tempMesh->tangent.assign(tempMesh->position.size(), Vec4(1.0f, 0.0f, 0.0f, 1.0f));
        TangentSpace tangentCalculator = TangentSpace();
        tangentCalculator.Generate(tempMesh.get());
    }

    // 密封验证（组外边圆环逐位保真+无退化三角；组内缝不再计入口径；B''软边界组报偏差口径）
    VerifyGroupSeal(clusterGroup.mipLevel, ringKeys, *tempMesh, softBorder);

    // 正式重建父簇（新切线随compaction进簇；分区同果）
    parentClusters.clear();
    if(singleParent)
    {
        // UE首分支产物：整包单簇（孤岛同住）——外边=合并网格拓扑border（无反向半边，本簇三角序=源序恒等映射）
        MeshClusterRef cluster = std::make_shared<MeshCluster>();
        cluster->mesh = std::make_shared<Mesh>(*tempMesh.get(), MergeOptions{.useVertexSubset = true, .vertexIndices = tempMesh->index});
        cluster->materialIndexes = labelsFromMesh(*tempMesh);
        const uint32_t triCount = (uint32_t)cluster->materialIndexes.size();
        std::vector<uint32_t> identity(triCount);
        for(uint32_t t = 0; t < triCount; t++) identity[t] = t;
        std::vector<unsigned char> all(triCount, 1);
        ComputePartExternalEdges(*cluster, *cluster->mesh, identity, all);
        cluster->sphereBound = BoundingSphere(cluster->mesh->position);
        cluster->boxBound = BoundingBox(cluster->mesh->aabb);
        parentClusters.push_back(cluster);
        MaterializeClusterRanges(parentClusters, 0, (uint32_t)parentClusters.size());
    }
    else
    {
        MeshRef parentMesh = std::make_shared<Mesh>(*tempMesh.get(), MergeOptions{.useVertexSubset = true, .vertexIndices = tempMesh->index});
        ClusterTriangles(parentMesh, labelsFromMesh(*tempMesh), parentClusters);
        // v2父簇材质区间化（排序连续化——v3页格式无条数上限，不为材质分簇）
        MaterializeClusterRanges(parentClusters, 0, (uint32_t)parentClusters.size());
    }

    //强制父节点的lod包围盒覆盖所有子节点lod包围盒
    for (auto& cluster : parentClusters)
    {
        cluster->mipLevel = clusterGroup.mipLevel + 1;
        cluster->lodBound = parentLodBound;
        cluster->lodError = parentLodError;
        cluster->groupID = groupIndex;      //生成组烙印（UE ClusterDAG.cpp:1077：同组产出的父簇共享GroupIndex，
                                            //下一层分组的bSiblings兄弟判定据此降权12——:716）
    }

    clusterGroup.lodBound = parentLodBound;
    clusterGroup.parentLodError = parentLodError;

    // v2组→父簇链接记账（树构建的DAG桥——父簇来源组由此反查）
    const uint32_t parentBase = (uint32_t)clusters.size();
    for (auto& cluster : parentClusters) clusters.push_back(cluster);
    clusterGroup.parentClusters.resize(parentClusters.size());
    for (uint32_t i = 0; i < parentClusters.size(); i++) clusterGroup.parentClusters[i] = parentBase + i;
}
