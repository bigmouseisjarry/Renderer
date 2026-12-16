// v2刀2-3步4：页自描述取数共享头（簇vert三兄弟+ray_query命中侧共用）。
// 依赖包含方先拉起伞头链（../gbuffer/include/common.glsl——set2的NANITE_PAGES/CLUSTER_ROW_KEYS在链上）。
// 布局常量与C++ NanitePage.h系出同源：页头48B（u32域：clusterCount@0 addressTableOffset@1 positions@2 indices@3
// normals@4 texCoords@5 tangents@6 colors@7 materialRanges@8）；地址行136B（v3：positionOffset@0 vertexCount@4
// indexOffset@8 triangleCountReal@12 normal@16 uv@20 tangent@24 color@28 box@32..56 sphere@56 lodError@72
// mip@76 rangeCount@80 rangeOffset@84 内联ranges@88×3；溢出=页ranges段+条目下标）
// ★刀3步2：加include guard——ray_query.glsl也引入本头（命中侧页解包），直包含+链包含双路同TU会重定义

#ifndef NANITE_PAGE_FETCH_GLSL
#define NANITE_PAGE_FETCH_GLSL

uint NaniteFetchU16(uint byteOffset)
{
    uint word = NANITE_PAGES.byte[byteOffset >> 2];
    return (byteOffset & 2u) != 0u ? (word >> 16) : (word & 0xFFFFu);
}

float NaniteFetchF32(uint u32Index)
{
    return uintBitsToFloat(NANITE_PAGES.byte[u32Index]);
}

// 地址行解析包（一次解包多次用）
struct NaniteRowInfo
{
    uint pageBase;          // 页基址（u32域）
    uint pageBytes;         // 页基址（字节域）
    uint row;               // 地址行（u32域）
    uint positionsBase;     // 段基址（字节，页内）
    uint indicesBase;
    uint positionOffset;
    uint indexOffset;
    uint triangleCountReal;
};

NaniteRowInfo NaniteUnpackRow(uint packed)
{
    NaniteRowInfo info;
    uint page = packed >> 16;
    uint clusterInPage = packed & 0xFFFF;
    info.pageBase = page * (128u * 1024u / 4u);
    info.pageBytes = page * (128u * 1024u);

    info.positionsBase = NANITE_PAGES.byte[info.pageBase + 2];
    info.indicesBase   = NANITE_PAGES.byte[info.pageBase + 3];
    info.row = info.pageBase + (NANITE_PAGES.byte[info.pageBase + 1] + clusterInPage * 136u) / 4u;

    info.positionOffset = NANITE_PAGES.byte[info.row + 0];
    info.indexOffset    = NANITE_PAGES.byte[info.row + 2];
    info.triangleCountReal = NANITE_PAGES.byte[info.row + 3];
    return info;
}

// 三角号→簇内顶点号（u16索引段；ghost域外部负责clamp）
uint NaniteFetchIndex(const NaniteRowInfo info, uint triangle, uint corner)
{
    return NaniteFetchU16(info.pageBytes + info.indicesBase + (info.indexOffset + triangle * 3u + corner) * 2u);
}

// 顶点位置（对象空间f32×3）
vec3 NaniteFetchPosition(const NaniteRowInfo info, uint vertex)
{
    uint pU32 = info.pageBase + (info.positionsBase / 4u) + (info.positionOffset + vertex) * 3u;
    return vec3(NaniteFetchF32(pU32 + 0), NaniteFetchF32(pU32 + 1), NaniteFetchF32(pU32 + 2));
}

// 属性段fetch（缺席哨兵0xFFFFFFFF→默认值；与簇vert同款语义）
vec3 NaniteFetchNormal(const NaniteRowInfo info, uint vertex)
{
    uint offset = NANITE_PAGES.byte[info.row + 4];
    uint segBase = NANITE_PAGES.byte[info.pageBase + 4];
    if(offset == 0xFFFFFFFFu || segBase == 0u) return vec3(0.0f, 0.0f, 1.0f);
    uint nU32 = info.pageBase + (segBase / 4u) + (offset + vertex) * 3u;
    return vec3(NaniteFetchF32(nU32 + 0), NaniteFetchF32(nU32 + 1), NaniteFetchF32(nU32 + 2));
}

vec2 NaniteFetchTexCoord(const NaniteRowInfo info, uint vertex)
{
    uint offset = NANITE_PAGES.byte[info.row + 5];
    uint segBase = NANITE_PAGES.byte[info.pageBase + 5];
    if(offset == 0xFFFFFFFFu || segBase == 0u) return vec2(0.0f);
    uint uU32 = info.pageBase + (segBase / 4u) + (offset + vertex) * 2u;
    return vec2(NaniteFetchF32(uU32 + 0), NaniteFetchF32(uU32 + 1));
}

vec4 NaniteFetchTangent(const NaniteRowInfo info, uint vertex)
{
    uint offset = NANITE_PAGES.byte[info.row + 6];
    uint segBase = NANITE_PAGES.byte[info.pageBase + 6];
    if(offset == 0xFFFFFFFFu || segBase == 0u) return vec4(1.0f, 0.0f, 0.0f, 1.0f);
    uint tU32 = info.pageBase + (segBase / 4u) + (offset + vertex) * 4u;
    return vec4(NaniteFetchF32(tU32 + 0), NaniteFetchF32(tU32 + 1), NaniteFetchF32(tU32 + 2), NaniteFetchF32(tU32 + 3));
}

vec3 NaniteFetchColor(const NaniteRowInfo info, uint vertex)
{
    uint offset = NANITE_PAGES.byte[info.row + 7];
    uint segBase = NANITE_PAGES.byte[info.pageBase + 7];
    if(offset == 0xFFFFFFFFu || segBase == 0u) return vec3(1.0f);
    uint cU32 = info.pageBase + (segBase / 4u) + (offset + vertex) * 3u;
    return vec3(NaniteFetchF32(cU32 + 0), NaniteFetchF32(cU32 + 1), NaniteFetchF32(cU32 + 2));
}

// 三角号→Section身份（票据双路：内联≤3@row+22 / 溢出页ranges段；ghost域调用方先clamp）
uint NaniteFetchSection(const NaniteRowInfo info, uint triangle)
{
    uint rangeCount = NANITE_PAGES.byte[info.row + 20];
    uint rangeBase;
    if(rangeCount <= 3u) rangeBase = info.row + 22;
    else rangeBase = info.pageBase + (NANITE_PAGES.byte[info.pageBase + 8] / 4u) + NANITE_PAGES.byte[info.row + 21] * 4u;
    for(uint r = 0; r < rangeCount; r++)
    {
        uint start = NANITE_PAGES.byte[rangeBase + r * 4u];
        uint count = NANITE_PAGES.byte[rangeBase + r * 4u + 1u];
        if(triangle >= start && triangle < start + count)
            return NANITE_PAGES.byte[rangeBase + r * 4u + 2u];
    }
    return 0u;
}

#endif // NANITE_PAGE_FETCH_GLSL
