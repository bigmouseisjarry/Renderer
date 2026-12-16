#include "Mesh.h"
#include "Core/Math/BoundingBox.h"

#include <cassert>
#include <cstdint>
#include <cstring>
#include <map>

Mesh::Mesh(const Mesh& mesh, const MergeOptions& options)
{
    Merge(mesh, options);
}

// 四旋钮正交（子集抽取/TRS烘焙/通道补齐/顶点去重），
//   三种调用形态一个函数承载——簇构建（子集+压缩）/摊平拼接（TRS+裸追加）/plain全量合并（全默认）。
//   目标槽位 = vertexBase起（dedup压缩序 或 源序），index条目逐条重映射。
void Mesh::Merge(const Mesh& other, const MergeOptions& options)
{
    // ---- 通道对齐断言（fill=true豁免——缺通道补默认正是本意）----
    uint32_t baseIndexSize = index.size();  //如果该mesh已有顶点，那需要保证可用的流是一致的
    if(baseIndexSize > 0 && !options.fillMissingChannels)
    {
        assert((position.size() > 0 && other.position.size() > 0)   || (position.size() == 0 && other.position.size() == 0));
        assert((normal.size() > 0 && other.normal.size() > 0)       || (normal.size() == 0 && other.normal.size() == 0));
        assert((tangent.size() > 0 && other.tangent.size() > 0)     || (tangent.size() == 0 && other.tangent.size() == 0));
        assert((texCoord.size() > 0 && other.texCoord.size() > 0)   || (texCoord.size() == 0 && other.texCoord.size() == 0));
        assert((color.size() > 0 && other.color.size() > 0)         || (color.size() == 0 && other.color.size() == 0));

        // 不合并骨骼
        assert(boneIndex.size() == 0 && other.boneIndex.size() == 0);
        assert(boneWeight.size() == 0 && other.boneWeight.size() == 0);
    }

    // ---- 顶点收集计划：源顶点号 → 目标绝对槽位（vertexBase起）----
    // dedup=true：仅被引用顶点去重压缩（首用序）；false：全量源顶点保序裸追加（含未引用——selection只决定发哪些index）
    std::map<uint32_t, uint32_t> indexMap;
    const uint32_t vertexBase = position.size();
    const auto& selection = options.useVertexSubset ? options.vertexIndices : other.index;
    if(options.dedupVertices)
    {
        for(uint32_t srcV : selection)
        {
            if(indexMap.find(srcV) == indexMap.end())  indexMap.emplace(srcV, vertexBase + (uint32_t)indexMap.size());
        }
    }
    else
    {
        const uint32_t srcVertexCount = (uint32_t)other.position.size();
        for(uint32_t v = 0; v < srcVertexCount; v++)  indexMap.emplace(v, vertexBase + v);
    }
    const uint32_t vertexCount = (uint32_t)indexMap.size();

    // ---- 空合并防御：selection/源为空 → 无顶点可拷，跳过全部后续操作（含包围盒的position[0]越界）----
    if(vertexCount == 0) return;

    // ---- 法线矩阵（applyTRS=true时烘焙方向量；false=恒等直拷）----
    const Mat3 normalMatrix = options.applyTRS
        ? Mat3(options.transform.inverse().transpose().block<3, 3>(0, 0))
        : Mat3::Identity();

    // ---- position：transform×齐次（applyTRS=false=直拷）；写入槽位=pair.second（已含vertexBase的绝对下标，勿再叠加）----
    position.resize(vertexBase + vertexCount);
    for (const auto& pair : indexMap)
    {
        Vec4 v4 = Vec4::Ones();
        v4.head<3>() = other.position[pair.first];
        position[pair.second] = options.applyTRS
            ? Vec3((options.transform * v4).head<3>())
            : Vec3(v4.head<3>());
    }
    // ---- normal：src有→（applyTRS？normalMatrix烘焙.normalized：直拷）；src缺→仅当目标已持有该通道时fill补默认(0,0,1) ----
    //    通道语义=并集（任一submesh有才有；四通道同构）：两侧皆无=通道缺席，不凭空建通道——
    //    否则默认值会整段进页/vertex buffer
    if(other.HasNormal())
    {
        if(normal.empty() && vertexBase > 0)      // 通道后出现：既有顶点先回填默认值对齐
        {
            assert(options.fillMissingChannels);  // fill=false的通道错配由上方对齐断言拦截
            normal.resize(vertexBase, Vec3(0.0f, 0.0f, 1.0f));
        }
        normal.resize(vertexBase + vertexCount);
        for(const auto& pair : indexMap)
            normal[pair.second] = options.applyTRS
                ? (normalMatrix * other.normal[pair.first]).normalized()
                : other.normal[pair.first];
    }
    else if(options.fillMissingChannels && !normal.empty())
    {
        normal.resize(vertexBase + vertexCount);
        for(uint32_t i = 0; i < vertexCount; i++)  normal[vertexBase + i] = Vec3(0.0f, 0.0f, 1.0f);
    }

    // ---- tangent：同构（默认(1,0,0,1)，w保留源值）----
    if(other.HasTangent())
    {
        if(tangent.empty() && vertexBase > 0)
        {
            assert(options.fillMissingChannels);
            tangent.resize(vertexBase, Vec4(1.0f, 0.0f, 0.0f, 1.0f));
        }
        tangent.resize(vertexBase + vertexCount);
        for(const auto& pair : indexMap)
        {
            Vec4 t = other.tangent[pair.first];
            if(options.applyTRS) t.head<3>() = normalMatrix * t.head<3>();
            tangent[pair.second] = t;
        }
    }
    else if(options.fillMissingChannels && !tangent.empty())
    {
        tangent.resize(vertexBase + vertexCount);
        for(uint32_t i = 0; i < vertexCount; i++)  tangent[vertexBase + i] = Vec4(1.0f, 0.0f, 0.0f, 1.0f);
    }

    // ---- texCoord：同构（默认(0,0)）----
    if(other.HasTexCoord())
    {
        if(texCoord.empty() && vertexBase > 0)
        {
            assert(options.fillMissingChannels);
            texCoord.resize(vertexBase, Vec2(0.0f, 0.0f));
        }
        texCoord.resize(vertexBase + vertexCount);
        for(const auto& pair : indexMap)  texCoord[pair.second] = other.texCoord[pair.first];
    }
    else if(options.fillMissingChannels && !texCoord.empty())
    {
        texCoord.resize(vertexBase + vertexCount);
        for(uint32_t i = 0; i < vertexCount; i++)  texCoord[vertexBase + i] = Vec2(0.0f, 0.0f);
    }

    // ---- color：同构（默认(1,1,1)）----
    if(other.HasColor())
    {
        if(color.empty() && vertexBase > 0)
        {
            assert(options.fillMissingChannels);
            color.resize(vertexBase, Vec3(1.0f, 1.0f, 1.0f));
        }
        color.resize(vertexBase + vertexCount);
        for(const auto& pair : indexMap)  color[pair.second] = other.color[pair.first];
    }
    else if(options.fillMissingChannels && !color.empty())
    {
        color.resize(vertexBase + vertexCount);
        for(uint32_t i = 0; i < vertexCount; i++)  color[vertexBase + i] = Vec3(1.0f, 1.0f, 1.0f);
    }

    // ---- index：selection条目 → 重映射目标槽位（追加在baseIndexSize后）----
    index.resize(baseIndexSize + selection.size());
    uint32_t out = 0;
    for(uint32_t srcV : selection)
        index[baseIndexSize + out++] = indexMap[srcV];

    // ---- 包围盒：按本网格实际顶点累加----
    // 旧逻辑Merge(other.aabb)只在"整份直拷"下成立：子集抽取/TRS烘焙后other.aabb不描述本网格——簇拷贝
    // 继承源网格整盒→cluster.mesh->aabb/boxBound=整模型盒（所有层所有簇）。Merge只追加顶点，既有区间
    // 不变→仅扫本次新增[vertexBase, vertexBase+vertexCount)（AxisAlignedBox逐点Merge=精确min/max）
    if(vertexBase == 0) this->aabb = AxisAlignedBox(this->position[0], {0, 0, 0});
    for(uint32_t v = vertexBase; v < vertexBase + vertexCount; v++) this->aabb.Merge(this->position[v]);
    this->sphere = BoundingSphere(this->aabb);
    this->box = BoundingBox(this->aabb);
}

// 阶段扫尾：顶点通道swap空向量=保证归还内存（shrink_to_fit只是请求）；元数据字段不动
void Mesh::ClearVertexChannels()
{
    std::vector<Vec3>().swap(position);
    std::vector<Vec3>().swap(normal);
    std::vector<Vec4>().swap(tangent);
    std::vector<Vec2>().swap(texCoord);
    std::vector<Vec3>().swap(color);
    std::vector<IVec4>().swap(boneIndex);
    std::vector<Vec4>().swap(boneWeight);
    std::vector<uint32_t>().swap(index);
}