#pragma once

#include <cstdint>
#include <vector>

class MeshCluster;

// Nanite页：纯打包格式——无流送状态（静态全驻留，PageStreamingStates全省），
// 128KB固定大小+簇上限258（NaniteEncodePageAssignment同款；f32布局下实际装箱约25-40簇/页，
// 258上限永不咬=只是clusterID打包引用{page:16,clusterInPage:16}的位宽锚）。
// 全LOD混层住页：粗→细线性序贪心装箱（局部性——同层相邻簇同页，粗层独占小页）。
//
// 页布局v3（v2+2-3步2：材质票据段进驻）：
//   [NanitePageHeader][NaniteClusterAddress × clusterCount]
//   [位置段 f32×3][法线段 f32×3][UV段 f32×2][切线段 f32×4][颜色段 f32×3][材质票据溢出段 16B/条][索引段 u16×384/簇]
// 各段基址在header（字节，自页首），簇内偏移在地址行（顶点单位；索引=u16单位）。
// 属性段可缺席（地址行0xFFFFFFFF=无该段，shader取默认值）——无UV/无切线的模型合法。
// 材质票据：地址行内联3条，超出溢出到页ranges段（count≤3读内联@88，否则段基址+条目下标）。
//
// 一份布局三吃：光栅fetch（2d巨型draw，含属性）/刀3 CLAS直引位置+索引段零物化/
// 命中解页取材质票据。索引恒384=128三角（ghost三角凑位，光栅零面积剔除）；真实三角数记在地址行只喂RT。
// 几何本体=簇私有块（f32连续位置+0基局部索引）——顶点数上限384（u16安全域）。

constexpr uint32_t NANITE_PAGE_SIZE = 128 * 1024;
constexpr uint32_t NANITE_MAX_CLUSTERS_PER_PAGE = 258;
constexpr uint32_t NANITE_PAGE_SEGMENT_ABSENT = 0xFFFFFFFFu;   // 属性段缺席哨兵（顶点单位偏移域）

// 材质区间票据（v3：无条数上限——内联3条+溢出到页ranges段，UE FPackedCluster同款：内联≤3超出转页偏移；
// 
struct NaniteMaterialRange
{
    uint32_t triangleStart = 0;     // 簇内真实三角形序号起点
    uint32_t triangleCount = 0;
    uint32_t materialID = 0;        // Section下标（稳定身份；GPU侧组件覆盖域经OBJECTS per-Section行解析）
    uint32_t _padding = 0;
};
constexpr uint32_t NANITE_INLINE_MATERIAL_RANGES = 3;

// 簇地址行（页头簇表；GPU/shader直接可读的POD布局，136B）
struct NaniteClusterAddress
{
    uint32_t positionOffset = 0;        // 位置段内偏移（单位=顶点，FetchVertex(v)=positions[positionOffset+v]）
    uint32_t vertexCount = 0;
    uint32_t indexOffset = 0;           // 索引段内偏移（单位=u16）
    uint32_t triangleCountReal = 0;     // 真实三角形数

    uint32_t normalOffset = NANITE_PAGE_SEGMENT_ABSENT;      // 法线段偏移（顶点单位；0xFFFFFFFF=无段）
    uint32_t texCoordOffset = NANITE_PAGE_SEGMENT_ABSENT;    // UV段偏移（同上）
    uint32_t tangentOffset = NANITE_PAGE_SEGMENT_ABSENT;     // 切线段偏移（同上）
    uint32_t colorOffset = NANITE_PAGE_SEGMENT_ABSENT;       // 颜色段偏移（同上）

    float boxMax[3] = {0, 0, 0};
    float boxMin[3] = {0, 0, 0};
    float sphere[4] = {0, 0, 0, 0};     // xyz+radius
    float lodError = 0;                 // 世界单位线性误差（2a定案）

    uint32_t mipLevel = 0;
    uint32_t materialRangeCount = 0;    // 票据条数（无上限）
    uint32_t materialRangeOffset = 0;   // 溢出段内条目下标（count>3时有效；ranges段住页数据）
    NaniteMaterialRange materialRanges[NANITE_INLINE_MATERIAL_RANGES];   // 内联3条@88
};

// 页头（48B固定）
struct NanitePageHeader
{
    uint32_t clusterCount = 0;
    uint32_t addressTableOffset = 0;    // =sizeof(header)，字段留作自描述
    uint32_t positionsOffset = 0;       // 位置段基址（字节，自页首）
    uint32_t indicesOffset = 0;         // 索引段基址（字节，自页首）
    uint32_t normalsOffset = 0;         // 法线段基址（0=整段缺席——所有簇该段皆无）
    uint32_t texCoordsOffset = 0;       // UV段基址（同上）
    uint32_t tangentsOffset = 0;        // 切线段基址（同上）
    uint32_t colorsOffset = 0;          // 颜色段基址（同上）
    uint32_t materialRangesOffset = 0;  // v3：材质票据溢出段基址（0=无溢出）
    uint32_t usedBytes = 0;
    uint32_t _reserved[2] = {0, 0};
};

// 一页的构建态：暂存段先攒数据，Finalize统一组装字节体（上传体）——
// 段基址依赖全部簇就位后才知道，追加期写死基址会两段互踩
struct NanitePage
{
    std::vector<NaniteClusterAddress> addresses;    // 簇地址表
    std::vector<float> positions;                   // 位置段暂存（f32×3连续）
    std::vector<float> normals;                     // 法线段暂存（f32×3）
    std::vector<float> texCoords;                   // UV段暂存（f32×2）
    std::vector<float> tangents;                    // 切线段暂存（f32×4）
    std::vector<float> colors;                      // 颜色段暂存（f32×3）
    std::vector<NaniteMaterialRange> materialRanges;    // v3：票据溢出段暂存（>3条的簇按序追加）
    std::vector<uint16_t> indices;                  // 索引段暂存（0基，恒384/簇）
    std::vector<uint8_t> bytes;                     // Finalize产物=上传体

    bool CanAppend(uint32_t positionCount, bool hasNormal, bool hasTexCoord, bool hasTangent, bool hasColor,
        uint32_t spillRangeCount) const;
    // v2票据自账本派生（cluster.materialIndexes经MaterializeClusterRanges=排序连续run；
    // range.materialID=Section下标稳定身份——GPU侧组件覆盖域经OBJECTS per-Section行解析）
    void AppendCluster(const MeshCluster& cluster);
    void Finalize();                                                    // 组装字节体+回写header
};

// 每簇落位（全局簇序与调用方传入序一致）
struct NaniteClusterPageAssignment
{
    uint32_t pageIndex = 0;
    uint32_t clusterInPage = 0;
};

// 贪心装箱：clusters须按粗→细线性序传入（调用方排序：mipLevel降序，同层按section/cluster序稳定）；
// materialIDs参数已退役：票据由各簇materialIndexes派生（Materialize后=排序连续run≤4条）
void BuildNanitePages(
    const std::vector<const MeshCluster*>& clusters,
    std::vector<NanitePage>& pages,
    std::vector<NaniteClusterPageAssignment>& assignments);

// CPU检测台（2b验收器）：逐簇解包比对源cluster mesh——位置/索引/属性逐位一致+bounds/误差/票据一致
void VerifyNanitePages(
    const std::vector<const MeshCluster*>& clusters,
    const std::vector<NanitePage>& pages,
    const std::vector<NaniteClusterPageAssignment>& assignments);
