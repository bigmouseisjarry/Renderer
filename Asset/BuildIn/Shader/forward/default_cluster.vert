#version 460
#extension GL_GOOGLE_include_directive : enable

#include "include/common.glsl"

// v2cluster vert页内取数版（与gbuffer/default_cluster.vert同构迁移；旧OBJECTS钥匙链休眠）

layout(location = 0) out vec4 OUT_POSITION;
layout(location = 1) out vec4 OUT_PREV_POSITION;
layout(location = 2) out vec3 OUT_VERTEX_COLOR;
layout(location = 3) out vec2 OUT_TEXCOORD;
layout(location = 4) out vec3 OUT_NORMAL;
layout(location = 5) out vec4 OUT_TANGENT;
layout(location = 6) out flat uint OUT_ID;
layout(location = 7) out flat uint OUT_PRIMITIVE_INSTANCE_ID;

const vec3 inspectColors[7] = {
	vec3(1.0f, 0.0f, 0.0f),
	vec3(0.0f, 1.0f, 0.0f),
	vec3(0.0f, 0.0f, 1.0f),
	vec3(1.0f, 1.0f, 0.0f),
	vec3(1.0f, 0.0f, 1.0f),
	vec3(0.0f, 1.0f, 1.0f),
	vec3(1.0f, 1.0f, 1.0f)
};

// NaniteFetchU16/F32本地副本已删（ray_query.glsl引入page_fetch.glsl共享头后同名冲突——
// 副本与共享头逐字节同语义，调用点自然落共享版）

void main()
{
    const uint rowBase = 2u * gl_InstanceIndex;   // 行自索引（12-13侧表退役刀：三钥匙在簇行自由格）
    uint packed = CLUSTER_ROW_KEYS[0].pair[rowBase + 1].w;   // @28：页打包引用{page:16,clusterInPage:16}
    uint page = packed >> 16;
    uint clusterInPage = packed & 0xFFFF;
    uint pageBase = page * (128 * 1024 / 4);

    uint positionsBase = NANITE_PAGES.byte[pageBase + 2];
    uint indicesBase   = NANITE_PAGES.byte[pageBase + 3];
    uint normalsBase   = NANITE_PAGES.byte[pageBase + 4];
    uint texCoordsBase = NANITE_PAGES.byte[pageBase + 5];
    uint tangentsBase  = NANITE_PAGES.byte[pageBase + 6];
    uint colorsBase    = NANITE_PAGES.byte[pageBase + 7];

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

    // 段基址是页内偏移——全局寻址必须加页基
    uint pageBytes = page * (128 * 1024);
    uint vertex = NaniteFetchU16(pageBytes + indicesBase + (indexOffset + gl_VertexIndex) * 2);

    uint pU32 = pageBase + (positionsBase / 4) + (positionOffset + vertex) * 3;
    vec4 pos = vec4(NaniteFetchF32(pU32 + 0), NaniteFetchF32(pU32 + 1), NaniteFetchF32(pU32 + 2), 1.0f);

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

    // ★刀5：材质=旁表列2（traversal合成期表2配方随簇烙定）——页票据区间扫描/FetchMaterialID
    // 覆盖域链退役（与gbuffer cluster vert逐行同构）
    uint materialID = CLUSTER_ROW_KEYS[0].pair[rowBase].y;   // @4：旁表列2语义保留

    // 检视模式2/3的三角号（ghost三角clamp保留——检视着色用）
    uint triangle = gl_VertexIndex / 3;
    uint realTriangles = NANITE_PAGES.byte[row + 3];              // triangleCountReal@12
    if(realTriangles > 0u && triangle >= realTriangles) triangle = realTriangles - 1u;

    OUT_POSITION = model * pos;
    OUT_PREV_POSITION = prevModel * pos;
    OUT_TEXCOORD = texCoord;
    OUT_NORMAL = worldNormal;
    OUT_TANGENT = worldTangent;
    OUT_ID = materialID;
    OUT_PRIMITIVE_INSTANCE_ID = primitiveInstanceID;

    if(GLOBAL_SETTING.clusterInspectMode == 0)  OUT_VERTEX_COLOR = color;
    if(GLOBAL_SETTING.clusterInspectMode == 1)  OUT_VERTEX_COLOR = inspectColors[clusterInPage % 7];
    if(GLOBAL_SETTING.clusterInspectMode == 2)  OUT_VERTEX_COLOR = inspectColors[triangle % 7];
    if(GLOBAL_SETTING.clusterInspectMode == 3)  OUT_VERTEX_COLOR = inspectColors[clusterInPage % 7] * vec3((triangle % 7) / 7.0f * 0.8f + 0.2f);

    gl_Position = CAMERA.viewProj * model * pos;
}
