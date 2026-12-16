#version 460
#extension GL_GOOGLE_include_directive : enable

#include "include/common.glsl"

// v2cluster vert页内取数版（Nanite树遍历产出packed引用→页自描述解包）。
// 旧链（OBJECTS.vertexID/indexID→per-section buffer对+MESH_CLUSTERS.indexOffset）就此休眠——
// 2d收尾时该路径随两级剔除一起退役。

layout(location = 0) out vec4 OUT_POSITION;
layout(location = 1) out vec4 OUT_PREV_POSITION;
layout(location = 2) out vec3 OUT_VERTEX_COLOR;
layout(location = 3) out vec2 OUT_TEXCOORD;
layout(location = 4) out vec3 OUT_NORMAL;
layout(location = 5) out vec4 OUT_TANGENT;
layout(location = 6) out flat uint OUT_ID;
layout(location = 7) out flat uint OUT_PRIMITIVE_INSTANCE_ID;

// —— 页自描述解包助手：本地副本已删（ray_query.glsl引入page_fetch.glsl共享头后同名冲突——
//    副本与共享头逐字节同语义，调用点自然落共享版）——

void main()
{
    const uint rowBase = 2u * gl_InstanceIndex;   // 行自索引（12-13侧表退役刀：三钥匙在簇行自由格）
    uint packed = CLUSTER_ROW_KEYS[0].pair[rowBase + 1].w;   // @28：页打包引用{page:16,clusterInPage:16}
    uint page = packed >> 16;
    uint clusterInPage = packed & 0xFFFF;
    uint pageBase = page * (128 * 1024 / 4);      // 页头u32基址

    // 页头基址（字节）：positions@8 indices@12 normals@16 texCoords@20 tangents@24 colors@28
    uint positionsBase = NANITE_PAGES.byte[pageBase + 2];
    uint indicesBase   = NANITE_PAGES.byte[pageBase + 3];
    uint normalsBase   = NANITE_PAGES.byte[pageBase + 4];
    uint texCoordsBase = NANITE_PAGES.byte[pageBase + 5];
    uint tangentsBase  = NANITE_PAGES.byte[pageBase + 6];
    uint colorsBase    = NANITE_PAGES.byte[pageBase + 7];

    // 簇地址行（148B）：positionOffset@0 vertexCount@4 indexOffset@8 normalOffset@16 texCoordOffset@20
    //                    tangentOffset@24 colorOffset@28 materialRangeCount@80 ranges@84(16B/条)
    uint row = pageBase + (NANITE_PAGES.byte[pageBase + 1] + clusterInPage * 136) / 4;
    uint positionOffset = NANITE_PAGES.byte[row + 0];
    uint indexOffset    = NANITE_PAGES.byte[row + 2];
    uint normalOffset   = NANITE_PAGES.byte[row + 4];
    uint texCoordOffset = NANITE_PAGES.byte[row + 5];
    uint tangentOffset  = NANITE_PAGES.byte[row + 6];
    uint colorOffset    = NANITE_PAGES.byte[row + 7];

    uint primitiveInstanceID = CLUSTER_ROW_KEYS[0].pair[rowBase + 1].z;   // @24：B行号
    mat4 model = FetchModel(primitiveInstanceID);
    mat4 prevModel = FetchPrevModel(primitiveInstanceID);

    // 索引段解顶点号（u16×384/簇；gl_VertexIndex∈[0,384)——384=128三角×3，ghost零面积自然剔除）
    // 段基址是页内偏移——全局寻址必须加页基
    uint pageBytes = page * (128 * 1024);
    uint vertex = NaniteFetchU16(pageBytes + indicesBase + (indexOffset + gl_VertexIndex) * 2);

    // 位置段（f32×3，全局u32=pageBase+页内）
    uint pU32 = pageBase + (positionsBase / 4) + (positionOffset + vertex) * 3;
    vec4 pos = vec4(NaniteFetchF32(pU32 + 0), NaniteFetchF32(pU32 + 1), NaniteFetchF32(pU32 + 2), 1.0f);

    // 属性段（缺席哨兵0xFFFFFFFF→默认值）
    vec3 worldNormal;
    if(normalOffset != 0xFFFFFFFFu && normalsBase != 0u)
    {
        uint nU32 = pageBase + (normalsBase / 4) + (normalOffset + vertex) * 3;
        worldNormal = FetchWorldNormal(vec3(NaniteFetchF32(nU32 + 0), NaniteFetchF32(nU32 + 1), NaniteFetchF32(nU32 + 2)), model);
    }
    else worldNormal = FetchWorldNormal(vec3(0.0f, 0.0f, 1.0f), model);

    vec4 worldTangent;
    if(tangentOffset != 0xFFFFFFFFu && tangentsBase != 0u)
    {
        uint tU32 = pageBase + (tangentsBase / 4) + (tangentOffset + vertex) * 4;
        worldTangent = FetchWorldTangent(vec4(NaniteFetchF32(tU32 + 0), NaniteFetchF32(tU32 + 1),
            NaniteFetchF32(tU32 + 2), NaniteFetchF32(tU32 + 3)), model);
    }
    else worldTangent = FetchWorldTangent(vec4(1.0f, 0.0f, 0.0f, 1.0f), model);

    vec3 color = vec3(1.0f);
    if(colorOffset != 0xFFFFFFFFu && colorsBase != 0u)
    {
        uint cU32 = pageBase + (colorsBase / 4) + (colorOffset + vertex) * 3;
        color = vec3(NaniteFetchF32(cU32 + 0), NaniteFetchF32(cU32 + 1), NaniteFetchF32(cU32 + 2));
    }

    vec2 texCoord = vec2(0.0f);
    if(texCoordOffset != 0xFFFFFFFFu && texCoordsBase != 0u)
    {
        uint uU32 = pageBase + (texCoordsBase / 4) + (texCoordOffset + vertex) * 2;
        texCoord = vec2(NaniteFetchF32(uU32 + 0), NaniteFetchF32(uU32 + 1));
    }

    // ★段轴正位收官刀（12-12）：材质=三角形级解析——gl_VertexIndex/3 → 扫簇头材质区间票据
    //   （内联3条@簇行u32[22..33]，count>3溢出段@页头[8]基址+簇行u32[21]条目下标）
    //   → range.materialID（资产级Section下标）→ 表1 cell（col0=GBuffer，BinColOfMeshPass静态映射）
    //   → 表2配方materialID。旁表列2（traversal烙的簇头首区间粗粒度）降级为零票据/查表失败兜底。
    //   旧"每根=每段"假设随traversal.comp同日刀退役——簇内跨段是bake常态（UE BuildMaterialRanges）
    uint materialID = CLUSTER_ROW_KEYS[0].pair[rowBase].y;   // @4：兜底（旁表列2语义保留）

    // 检视模式2/3的三角号（ghost三角clamp保留——检视着色用）
    uint triangle = gl_VertexIndex / 3;
    uint realTriangles = NANITE_PAGES.byte[row + 3];              // triangleCountReal@12
    if(realTriangles > 0u && triangle >= realTriangles) triangle = realTriangles - 1u;

    {
        uint rangeCount = NANITE_PAGES.byte[row + 20];            // materialRangeCount@80
        uint section = 0xFFFFFFFFu;
        if(rangeCount <= 3u)                                      // 内联票据（簇行u32[22..33]）
        {
            for(uint ri = 0u; ri < rangeCount; ri++)
            {
                uint base = row + 22u + ri * 4u;                  // ranges[ri]：{tStart,tCount,section,pad}
                uint tStart = NANITE_PAGES.byte[base];
                uint tCount = NANITE_PAGES.byte[base + 1];
                if(triangle >= tStart && triangle < tStart + tCount) { section = NANITE_PAGES.byte[base + 2]; break; }
            }
        }
        else                                                      // 溢出票据：AppendCluster把全部cnt条压页段（mro起），内联槽留零——
        {                                                         // 段内[0,cnt)即ranges[0..cnt)，12-12差3偏移案（mro+ri-3只扫到首条）
            uint segBase = pageBase + NANITE_PAGES.byte[pageBase + 8] / 4u;   // 页头[8]=materialRangesOffset（字节）
            for(uint ri = 0u; ri < rangeCount; ri++)
            {
                uint base = segBase + (NANITE_PAGES.byte[row + 21] + ri) * 4u;
                uint tStart = NANITE_PAGES.byte[base];
                uint tCount = NANITE_PAGES.byte[base + 1];
                if(triangle >= tStart && triangle < tStart + tCount) { section = NANITE_PAGES.byte[base + 2]; break; }
            }
        }
        if(section != 0xFFFFFFFFu)
        {
            uint compIdx = PRIMITIVE_INSTANCES.instances[primitiveInstanceID].primitiveIndex;
            PrimitiveRow ncomp = PRIMITIVES.primitives[compIdx];
            uint cell = BIN_VERDICT_TABLE.cells[ncomp.binTableOffset + section];   // col0=GBuffer（栏0×宽度=偏移0）
            if(cell != 0xFFFFu) materialID = BIN_RECIPE_TABLE.recipes[cell].materialID;
        }
    }

    OUT_POSITION = model * pos;
    OUT_PREV_POSITION = prevModel * pos;
    OUT_TEXCOORD = texCoord;
    OUT_NORMAL = worldNormal;
    OUT_TANGENT = worldTangent;
    OUT_ID = materialID;                        // 三角形级材质（票据→段→表1→表2；兜底=旁表列2）
    OUT_PRIMITIVE_INSTANCE_ID = primitiveInstanceID;

    OUT_VERTEX_COLOR = color;

    gl_Position = CAMERA.viewProj * model * pos;
}
