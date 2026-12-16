#include "NanitePage.h"
#include "Core/Log/Log.h"
#include "MeshCluster.h"

#include <cassert>
#include <cstring>

static_assert(sizeof(NaniteMaterialRange) == 16);
static_assert(sizeof(NaniteClusterAddress) == 136);
static_assert(sizeof(NanitePageHeader) == 48);
static_assert((NANITE_PAGE_SIZE % 4) == 0);

bool NanitePage::CanAppend(uint32_t positionCount, bool hasNormal, bool hasTexCoord, bool hasTangent, bool hasColor,
    uint32_t spillRangeCount) const
{
    if(addresses.size() >= NANITE_MAX_CLUSTERS_PER_PAGE) return false;

    // 注意：暂存段按float计数——字节数=float数×4，勿把float数当顶点数（2b曾因此容量4×高估）
    const uint32_t addressBytes = uint32_t((addresses.size() + 1) * sizeof(NaniteClusterAddress));
    const uint32_t positionBytes = uint32_t(positions.size() + positionCount * 3) * uint32_t(sizeof(float));
    const uint32_t normalBytes = uint32_t(normals.size() + (hasNormal ? positionCount * 3 : 0)) * uint32_t(sizeof(float));
    const uint32_t texCoordBytes = uint32_t(texCoords.size() + (hasTexCoord ? positionCount * 2 : 0)) * uint32_t(sizeof(float));
    const uint32_t tangentBytes = uint32_t(tangents.size() + (hasTangent ? positionCount * 4 : 0)) * uint32_t(sizeof(float));
    const uint32_t colorBytes = uint32_t(colors.size() + (hasColor ? positionCount * 3 : 0)) * uint32_t(sizeof(float));
    const uint32_t rangeBytes = uint32_t(materialRanges.size() + spillRangeCount) * uint32_t(sizeof(NaniteMaterialRange));
    const uint32_t indexBytes = uint32_t(indices.size() + MeshCluster::CLUSTER_SIZE * 3) * uint32_t(sizeof(uint16_t));
    const uint32_t total = sizeof(NanitePageHeader) + addressBytes + positionBytes + normalBytes +
        texCoordBytes + tangentBytes + colorBytes + rangeBytes + indexBytes;
    return total <= NANITE_PAGE_SIZE;
}

void NanitePage::AppendCluster(const MeshCluster& cluster)
{
    assert(cluster.mesh && cluster.mesh->index.size() == MeshCluster::CLUSTER_SIZE * 3);    // FixSize恒384
    assert(cluster.mesh->position.size() > 0 && cluster.mesh->position.size() <= 384);      // u16安全域
    assert(cluster.materialIndexes.size() == cluster.triangleCountReal);                    // 账本=真实三角域
    assert(cluster.materialIndexes.size() > 0);

    const bool hasNormal = cluster.mesh->HasNormal();
    const bool hasTexCoord = cluster.mesh->HasTexCoord();
    const bool hasTangent = cluster.mesh->HasTangent();
    const bool hasColor = cluster.mesh->HasColor();

    NaniteClusterAddress address = {};
    address.positionOffset = (uint32_t)(positions.size() / 3);      // 顶点单位（段暂存按float攒，此处换算）
    address.vertexCount = (uint32_t)cluster.mesh->position.size();
    address.indexOffset = (uint32_t)indices.size();
    address.triangleCountReal = cluster.triangleCountReal;
    if(hasNormal)   address.normalOffset = (uint32_t)(normals.size() / 3);
    if(hasTexCoord) address.texCoordOffset = (uint32_t)(texCoords.size() / 2);
    if(hasTangent)  address.tangentOffset = (uint32_t)(tangents.size() / 4);
    if(hasColor)    address.colorOffset = (uint32_t)(colors.size() / 3);

    for(uint32_t i = 0; i < 3; i++)
    {
        address.boxMax[i] = cluster.boxBound.maxBound(i);
        address.boxMin[i] = cluster.boxBound.minBound(i);
    }
    address.sphere[0] = cluster.sphereBound.center.x();
    address.sphere[1] = cluster.sphereBound.center.y();
    address.sphere[2] = cluster.sphereBound.center.z();
    address.sphere[3] = cluster.sphereBound.radius;
    address.lodError = cluster.lodError;
    address.mipLevel = cluster.mipLevel;

    // v2票据自账本扫描（Materialize后=排序连续run；range.materialID=Section下标稳定身份）。
    // 内联≤3条，超出溢出到页ranges段（地址行记条目下标）；ghost三角不单独立票——消费侧clamp到真实域。
    // ★溢出段文法（12-12差3偏移案定谳）：spill路径压段的是全部cnt条（非尾部cnt-3条）——
    //   段内[mro, mro+cnt)即ranges[0..cnt)，消费侧（gb_cluster.vert）按此寻址
    {
        std::vector<NaniteMaterialRange> ranges;
        for(uint32_t t = 0; t < cluster.materialIndexes.size(); )
        {
            const uint32_t label = cluster.materialIndexes[t];
            uint32_t run = 1;
            while(t + run < cluster.materialIndexes.size() && cluster.materialIndexes[t + run] == label) run++;
            ranges.push_back({t, run, label, 0});
            t += run;
        }
        address.materialRangeCount = (uint32_t)ranges.size();
        if(ranges.size() <= NANITE_INLINE_MATERIAL_RANGES)
        {
            for(uint32_t r = 0; r < ranges.size(); r++) address.materialRanges[r] = ranges[r];
        }
        else
        {
            address.materialRangeOffset = (uint32_t)materialRanges.size();
            for(auto& range : ranges) materialRanges.push_back(range);
        }
    }

    for(uint32_t v = 0; v < address.vertexCount; v++)
    {
        positions.push_back(cluster.mesh->position[v].x());
        positions.push_back(cluster.mesh->position[v].y());
        positions.push_back(cluster.mesh->position[v].z());
    }
    if(hasNormal)
        for(uint32_t v = 0; v < address.vertexCount; v++)
        {
            normals.push_back(cluster.mesh->normal[v].x());
            normals.push_back(cluster.mesh->normal[v].y());
            normals.push_back(cluster.mesh->normal[v].z());
        }
    if(hasTexCoord)
        for(uint32_t v = 0; v < address.vertexCount; v++)
        {
            texCoords.push_back(cluster.mesh->texCoord[v].x());
            texCoords.push_back(cluster.mesh->texCoord[v].y());
        }
    if(hasTangent)
        for(uint32_t v = 0; v < address.vertexCount; v++)
        {
            tangents.push_back(cluster.mesh->tangent[v].x());
            tangents.push_back(cluster.mesh->tangent[v].y());
            tangents.push_back(cluster.mesh->tangent[v].z());
            tangents.push_back(cluster.mesh->tangent[v].w());
        }
    if(hasColor)
        for(uint32_t v = 0; v < address.vertexCount; v++)
        {
            colors.push_back(cluster.mesh->color[v].x());
            colors.push_back(cluster.mesh->color[v].y());
            colors.push_back(cluster.mesh->color[v].z());
        }
    for(uint32_t i = 0; i < MeshCluster::CLUSTER_SIZE * 3; i++)
        indices.push_back(uint16_t(cluster.mesh->index[i]));

    addresses.push_back(address);
}

void NanitePage::Finalize()
{
    NanitePageHeader header = {};
    header.clusterCount = (uint32_t)addresses.size();
    header.addressTableOffset = sizeof(NanitePageHeader);
    header.positionsOffset = header.addressTableOffset + header.clusterCount * uint32_t(sizeof(NaniteClusterAddress));
    header.normalsOffset = header.positionsOffset + uint32_t(positions.size()) * uint32_t(sizeof(float));
    header.texCoordsOffset = header.normalsOffset + uint32_t(normals.size()) * uint32_t(sizeof(float));
    header.tangentsOffset = header.texCoordsOffset + uint32_t(texCoords.size()) * uint32_t(sizeof(float));
    header.colorsOffset = header.tangentsOffset + uint32_t(tangents.size()) * uint32_t(sizeof(float));
    header.materialRangesOffset = header.colorsOffset + uint32_t(colors.size()) * uint32_t(sizeof(float));
    header.indicesOffset = header.materialRangesOffset + uint32_t(materialRanges.size()) * uint32_t(sizeof(NaniteMaterialRange));
    if(normals.empty()) header.normalsOffset = 0;            // 整段缺席（0=基址，地址行哨兵为细粒度主判）
    if(texCoords.empty()) header.texCoordsOffset = 0;
    if(tangents.empty()) header.tangentsOffset = 0;
    if(colors.empty()) header.colorsOffset = 0;
    if(materialRanges.empty()) header.materialRangesOffset = 0;
    header.usedBytes = header.indicesOffset + uint32_t(indices.size()) * uint32_t(sizeof(uint16_t));
    if(header.usedBytes < header.indicesOffset) header.usedBytes = NANITE_PAGE_SIZE;   // 全空段的退化防御
    assert(header.usedBytes <= NANITE_PAGE_SIZE);

    bytes.assign(NANITE_PAGE_SIZE, 0);
    memcpy(bytes.data(), &header, sizeof(header));
    memcpy(bytes.data() + header.addressTableOffset, addresses.data(), header.clusterCount * sizeof(NaniteClusterAddress));
    memcpy(bytes.data() + header.positionsOffset, positions.data(), positions.size() * sizeof(float));
    if(!normals.empty())   memcpy(bytes.data() + header.normalsOffset, normals.data(), normals.size() * sizeof(float));
    if(!texCoords.empty()) memcpy(bytes.data() + header.texCoordsOffset, texCoords.data(), texCoords.size() * sizeof(float));
    if(!tangents.empty())  memcpy(bytes.data() + header.tangentsOffset, tangents.data(), tangents.size() * sizeof(float));
    if(!colors.empty())    memcpy(bytes.data() + header.colorsOffset, colors.data(), colors.size() * sizeof(float));
    if(!materialRanges.empty()) memcpy(bytes.data() + header.materialRangesOffset, materialRanges.data(), materialRanges.size() * sizeof(NaniteMaterialRange));
    memcpy(bytes.data() + header.indicesOffset, indices.data(), indices.size() * sizeof(uint16_t));
}

void BuildNanitePages(
    const std::vector<const MeshCluster*>& clusters,
    std::vector<NanitePage>& pages,
    std::vector<NaniteClusterPageAssignment>& assignments)
{
    pages.clear();
    assignments.clear();
    assignments.resize(clusters.size());

    for(uint32_t i = 0; i < clusters.size(); i++)
    {
        const auto& mesh = clusters[i]->mesh;
        const bool hasNormal = mesh->HasNormal();
        const bool hasTexCoord = mesh->HasTexCoord();
        const bool hasTangent = mesh->HasTangent();
        const bool hasColor = mesh->HasColor();
        // v3：票据溢出条数预算（>3条的簇溢出段按16B/条记账）
        uint32_t spillRanges = 0;
        for(uint32_t t = 0; t < clusters[i]->materialIndexes.size(); )
        {
            const uint32_t label = clusters[i]->materialIndexes[t];
            while(t < clusters[i]->materialIndexes.size() && clusters[i]->materialIndexes[t] == label) t++;
            spillRanges++;
        }
        if(spillRanges <= NANITE_INLINE_MATERIAL_RANGES) spillRanges = 0;
        // 溢出预算按全票据条数记：AppendCluster 的溢出段存全 R 条（VerifyNanitePages 亦按 R 条解析）——
        // 旧按 R-3 条记账每溢出簇少 48B，页贴满时 Finalize 写越界
        // else spillRanges -= NANITE_INLINE_MATERIAL_RANGES;
        // 贪心：当前页装不下（含整页空页装不下的病态单簇）则开新页
        if(pages.empty() || !pages.back().CanAppend((uint32_t)mesh->position.size(), hasNormal, hasTexCoord, hasTangent, hasColor, spillRanges))
        {
            NanitePage page = {};
            pages.push_back(std::move(page));
        }
        NanitePage& page = pages.back();
        page.AppendCluster(*clusters[i]);
        assignments[i] = {uint32_t(pages.size() - 1), uint32_t(page.addresses.size() - 1)};
    }
    for(auto& page : pages) page.Finalize();
}

void VerifyNanitePages(
    const std::vector<const MeshCluster*>& clusters,
    const std::vector<NanitePage>& pages,
    const std::vector<NaniteClusterPageAssignment>& assignments)
{
    uint32_t positionMismatch = 0, indexMismatch = 0, attributeMismatch = 0, metaMismatch = 0, rangeMismatch = 0;

    for(uint32_t i = 0; i < clusters.size(); i++)
    {
        const MeshCluster& cluster = *clusters[i];
        const NanitePage& page = pages[assignments[i].pageIndex];
        const NanitePageHeader& header = *reinterpret_cast<const NanitePageHeader*>(page.bytes.data());
        const NaniteClusterAddress* table = reinterpret_cast<const NaniteClusterAddress*>(page.bytes.data() + header.addressTableOffset);
        const NaniteClusterAddress& address = table[assignments[i].clusterInPage];

        // 元数据
        if(address.vertexCount != cluster.mesh->position.size() ||
           address.triangleCountReal != cluster.triangleCountReal ||
           address.lodError != cluster.lodError ||
           address.mipLevel != cluster.mipLevel)
            metaMismatch++;

        // 票据对账（v3）：内联/溢出双路解析须与账本逐条一致（start/count/Section身份）+覆盖全真实三角域
        {
            const NaniteMaterialRange* ranges = address.materialRanges;
            if(address.materialRangeCount > NANITE_INLINE_MATERIAL_RANGES)
            {
                ranges = reinterpret_cast<const NaniteMaterialRange*>(page.bytes.data() + header.materialRangesOffset)
                    + address.materialRangeOffset;
            }
            uint32_t covered = 0;
            for(uint32_t r = 0; r < address.materialRangeCount; r++)
            {
                const uint32_t start = ranges[r].triangleStart;
                const uint32_t count = ranges[r].triangleCount;
                if(start != covered) { rangeMismatch++; break; }                 // 连续无缝
                covered += count;
                for(uint32_t t = 0; t < count; t++)
                    if(cluster.materialIndexes[start + t] != ranges[r].materialID)
                    { rangeMismatch++; break; }
            }
            if(covered != cluster.triangleCountReal) rangeMismatch++;
        }

        // 位置逐位
        const float* positions = reinterpret_cast<const float*>(page.bytes.data() + header.positionsOffset) + address.positionOffset * 3;
        for(uint32_t v = 0; v < address.vertexCount; v++)
        {
            if(positions[v * 3 + 0] != cluster.mesh->position[v].x() ||
               positions[v * 3 + 1] != cluster.mesh->position[v].y() ||
               positions[v * 3 + 2] != cluster.mesh->position[v].z())
            {
                positionMismatch++;
                break;
            }
        }

        // 属性逐位（段缺席↔流缺席对账+在场逐位）
        auto verifyAttribute = [&](bool streamPresent, uint32_t offset, uint32_t headerBase,
            const float* streamData, uint32_t floatsPerVertex)
        {
            if(!streamPresent)
            {
                if(offset != NANITE_PAGE_SEGMENT_ABSENT) attributeMismatch++;
                return;
            }
            if(offset == NANITE_PAGE_SEGMENT_ABSENT || headerBase == 0) { attributeMismatch++; return; }
            const float* segment = reinterpret_cast<const float*>(page.bytes.data() + headerBase) + offset * floatsPerVertex;
            for(uint32_t v = 0; v < address.vertexCount; v++)
                for(uint32_t k = 0; k < floatsPerVertex; k++)
                    if(segment[v * floatsPerVertex + k] != streamData[v * floatsPerVertex + k])
                    {
                        attributeMismatch++;
                        return;
                    }
        };
        verifyAttribute(cluster.mesh->HasNormal(), address.normalOffset, header.normalsOffset,
            reinterpret_cast<const float*>(cluster.mesh->normal.data()), 3);
        verifyAttribute(cluster.mesh->HasTexCoord(), address.texCoordOffset, header.texCoordsOffset,
            reinterpret_cast<const float*>(cluster.mesh->texCoord.data()), 2);
        verifyAttribute(cluster.mesh->HasTangent(), address.tangentOffset, header.tangentsOffset,
            reinterpret_cast<const float*>(cluster.mesh->tangent.data()), 4);
        verifyAttribute(cluster.mesh->HasColor(), address.colorOffset, header.colorsOffset,
            reinterpret_cast<const float*>(cluster.mesh->color.data()), 3);

        // 索引逐位（u16回扩）
        const uint16_t* indices = reinterpret_cast<const uint16_t*>(page.bytes.data() + header.indicesOffset) + address.indexOffset;
        for(uint32_t k = 0; k < MeshCluster::CLUSTER_SIZE * 3; k++)
        {
            if(indices[k] != cluster.mesh->index[k])
            {
                indexMismatch++;
                break;
            }
        }
    }

    // 页填充dump（前5页）+汇总统计（原Model层ENGINE_LOG_INFO收编于此；文案原样保冒烟判据grep"Nanite pages"）
    uint64_t usedBytes = 0;
    for(uint32_t p = 0; p < pages.size(); p++)
    {
        const NanitePageHeader& header = *reinterpret_cast<const NanitePageHeader*>(pages[p].bytes.data());
        usedBytes += header.usedBytes;
        if(p < 5)
            LOG_DEBUG("[NanitePage] page %d: clusters %d, used %d/%d bytes (%.1f%%)",
                p, header.clusterCount, header.usedBytes, NANITE_PAGE_SIZE,
                100.0f * float(header.usedBytes) / float(NANITE_PAGE_SIZE));
    }
    LOG_DEBUG("Nanite pages: %d clusters -> %d pages, fill %.1f%% (%dKB used)",
        (uint32_t)clusters.size(), (uint32_t)pages.size(),
        100.0f * (float)usedBytes / ((float)pages.size() * NANITE_PAGE_SIZE),
        (uint32_t)(usedBytes / 1024));

    if(positionMismatch || indexMismatch || attributeMismatch || metaMismatch || rangeMismatch)
        LOG_DEBUG("[NanitePageVerify] FAILED: clusters %d, positionMismatch %d, indexMismatch %d, attributeMismatch %d, metaMismatch %d, rangeMismatch %d",
            (uint32_t)clusters.size(), positionMismatch, indexMismatch, attributeMismatch, metaMismatch, rangeMismatch);
    else
        LOG_DEBUG("[NanitePageVerify] OK: %d clusters in %d pages",
            (uint32_t)clusters.size(), (uint32_t)pages.size());
}
