#pragma once

#include "VirtualMesh.h"
#include "Core/Log/Log.h"

#include <algorithm>
#include <cstdint>

void LogClusterSize(std::vector<MeshClusterRef>& clusters, uint32_t begin, uint32_t end) 
{
    float maxsz = 0, minsz = 100000, avgsz = 0;
    for (uint32_t i = begin; i < end; i++) 
    {
        auto& cluster = clusters[i];
        //assert(cluster->verts.size() < 256);

        float sz = cluster->mesh->index.size() / 3.0;
        if (sz > maxsz) maxsz = sz;
        if (sz < minsz) minsz = sz;
        avgsz += sz;
    }
    avgsz /= end - begin;
    LOG_DEBUG("cluster size: max=%f, min=%f, avg=%f\n", maxsz, minsz, avgsz);
}

void LogGroupSize(std::vector<MeshClusterGroup>& groups, uint32_t begin, uint32_t end)
{
    float maxsz = 0, minsz = 100000, avgsz = 0;
    for (uint32_t i = begin; i < end; i++) 
    {
        float sz = groups[i].clusters.size();

        if (sz > maxsz) maxsz = sz;
        if (sz < minsz) minsz = sz;
        avgsz += sz;
    }
    avgsz /= end - begin;
    LOG_DEBUG("groups size: max=%f, min=%f, avg=%f\n", maxsz, minsz, avgsz);
}

void VirtualMesh::Build(MeshRef mesh, std::vector<MeshClusterGroup>& outClusterGroups,const std::vector<uint32_t>* triangleLabels)
{
    // v2账本源（nullptr=全0——非Nanite调用方兼容）
    std::vector<uint32_t> uniformLabels;
    if(!triangleLabels)
    {
        uniformLabels.assign(mesh->TriangleNum(), 0);
        triangleLabels = &uniformLabels;
    }
    assert(triangleLabels->size() == mesh->TriangleNum());

    ClusterTriangles(mesh, *triangleLabels, clusters);
    MaterializeClusterRanges(clusters, 0, (uint32_t)clusters.size());    // lod0区间化（步1=材质纯恒空转）

    uint32_t originTriangles = mesh->TriangleNum();
    uint32_t levelOffset = 0;  
    uint32_t mipLevel = 0;
    uint32_t prevGroupNum = 0;

    LOG_DEBUG("VirtualMesh::Build origin triangles [%d]\n", originTriangles);
    while (true) 
    {
        uint32_t triangles = 0;
        for(int i = levelOffset; i < clusters.size(); i++)
            triangles += clusters[i]->mesh->TriangleNum();
        uint32_t groups = outClusterGroups.size() - prevGroupNum;

        LOG_DEBUG("VirtualMesh::Build generate level [%d] clusters: [%d] [%d] [%d]\n", mipLevel, (uint32_t)clusters.size() - levelOffset, triangles, groups);

        //LogClusterSize(clusters, levelOffset, clusters.size());

        uint32_t numLevelClusters = clusters.size() - levelOffset;   
        if (numLevelClusters == 0) break; //上轮循环未生成新的cluster，终止循环

        uint32_t prevClusterNum = clusters.size();
        prevGroupNum = outClusterGroups.size();

        // 本层组外边表（一次建，层内全部组共用——含"≤GROUP_SIZE直并单组"路径）
        BorderKeyTable levelBorders;
        BuildLevelBorderTable(clusters, levelOffset, prevClusterNum, levelBorders);
                                                                    //UE 还给了一个continue条件？？
        if (numLevelClusters <= MeshClusterGroup::GROUP_SIZE)       //当聚类数目小于group的最大cluster数目MeshClusterGroup::GROUP_SIZE时，可以直接合并成一个group了，
        {                                                           //group的边界边之类的信息也不需要收集
            MeshClusterGroup group = {};                            // 值语义：先填满再move入表（组无共享所有权）
            group.mipLevel = mipLevel;

            for (int i = 0; i < numLevelClusters; i++) group.clusters.push_back(levelOffset + i);

            if (numLevelClusters == 1)    //上轮循环生成的新cluster数目只有一个，终止循环（最后一轮也要建立group，再退出）
            {
                auto& cluster = clusters[group.clusters[0]];
                group.lodBound = cluster->lodBound;
                group.parentLodError = 1e10f;   //顶层无效值（UE RootClusterGroup:842同款——绝对域哨兵，消1000真值碰撞风险）
                outClusterGroups.push_back(std::move(group));
                break;
            }
            outClusterGroups.push_back(std::move(group));
        }
        else 
        {
            GroupClusters(
                clusters,
                levelOffset,
                numLevelClusters,
                outClusterGroups,
                mipLevel);
        }
        
        //LogGroupSize(outClusterGroups, prevGroupNum, outClusterGroups.size());

        for (uint32_t i = prevGroupNum; i < outClusterGroups.size(); i++)
        {
            BuildParentClusters(outClusterGroups[i], clusters, levelBorders, i);
        }

        // v2层必须严格收缩否则终止（材质区间分裂可抵消简化收缩；孤岛簇永不并合。
        // 本层簇=该区域最终表示，组自成根由树端搁浅回收处理——旧终止条件"到1簇"对不连续几何不可达）
        if(clusters.size() - prevClusterNum >= numLevelClusters) break;

        levelOffset = prevClusterNum;
        mipLevel++;
    }
    numMipLevel = mipLevel + 1;

    // 顶点数超限拆簇（UE ConstrainClusters）：碎片多的簇顶点数可到3×128=384>CLAS设备上限256——须在FixSize前（真实三角域）
    ConstrainClusterVertices(clusters, outClusterGroups);

    for (auto& cluster : clusters) cluster->FixSize();

    // 空间数据（Mesh等价面）：lod0簇bounds并集——播种+Merge（Model.cpp段bounds同款姿势；
    // 避开BoundingBox::Merge的floor/ceil取整，保持与输入mesh逐位一致的可对账性）
    bool boundsFirst = true;
    for(auto& cluster : clusters)
    {
        if(cluster->mipLevel != 0) continue;
        if(boundsFirst) { aabb = AxisAlignedBox(cluster->boxBound.minBound, Vec3::Zero()); boundsFirst = false; }
        aabb.Merge(cluster->boxBound.minBound);
        aabb.Merge(cluster->boxBound.maxBound);
    }
    if(!boundsFirst)
    {
        sphere = BoundingSphere(aabb);
        box = BoundingBox(aabb);

        // 分区精确性对账
        const BoundingBox reference(mesh->aabb);
        const bool exact = (box.minBound.array() == reference.minBound.array()).all() &&
                           (box.maxBound.array() == reference.maxBound.array()).all();
        if(exact)
            LOG_DEBUG("[NaniteBounds][OK] lod0 partition bit-exact, clusters %d\n", (uint32_t)clusters.size());
        else
            LOG_DEBUG("[NaniteBounds][MISMATCH!] union min(%.3f,%.3f,%.3f) max(%.3f,%.3f,%.3f)"
                " vs mesh min(%.3f,%.3f,%.3f) max(%.3f,%.3f,%.3f)\n",
                box.minBound.x(), box.minBound.y(), box.minBound.z(), box.maxBound.x(), box.maxBound.y(), box.maxBound.z(),
                reference.minBound.x(), reference.minBound.y(), reference.minBound.z(), reference.maxBound.x(), reference.maxBound.y(), reference.maxBound.z());
    }

    //LOG_DEBUG("VirtualMesh::Build success. origin triangles: %d, total clusters: %d, total mip levels: %d\n", originTriangles, (uint32_t)clusters.size(), numMipLevel);
}