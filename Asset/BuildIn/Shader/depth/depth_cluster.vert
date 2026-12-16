#version 460
#extension GL_GOOGLE_include_directive : enable

#include "include/common.glsl"

// v2cluster vert页内取数版（与gbuffer/default_cluster.vert同构——深度槽与GBuffer槽同主相机，
// 两槽同走树遍历=LOD选层一致，深度/着色零错位）。旧OBJECTS钥匙链就此休眠。

layout(location = 0) out vec2 OUT_TEXCOORD;
layout(location = 1) out uint OUT_ID;

// NaniteFetchU16/F32本地副本已删（ray_query.glsl引入page_fetch.glsl共享头后同名冲突——
// 本地副本与共享头逐字节同语义，调用点自然落共享版）

void main()
{
    const uint rowBase = 2u * gl_InstanceIndex;   // 行自索引（12-13侧表退役刀：三钥匙在簇行自由格）
    uint packed = CLUSTER_ROW_KEYS[0].pair[rowBase + 1].w;   // @28：页打包引用{page:16,clusterInPage:16}
    uint page = packed >> 16;
    uint clusterInPage = packed & 0xFFFF;
    uint pageBase = page * (128 * 1024 / 4);

    uint positionsBase = NANITE_PAGES.byte[pageBase + 2];
    uint indicesBase   = NANITE_PAGES.byte[pageBase + 3];
    uint texCoordsBase = NANITE_PAGES.byte[pageBase + 5];

    uint row = pageBase + (NANITE_PAGES.byte[pageBase + 1] + clusterInPage * 136) / 4;
    uint positionOffset = NANITE_PAGES.byte[row + 0];
    uint indexOffset    = NANITE_PAGES.byte[row + 2];
    uint texCoordOffset = NANITE_PAGES.byte[row + 5];

    uint primitiveInstanceID = CLUSTER_ROW_KEYS[0].pair[rowBase + 1].z;   // @24：B行号
    mat4 model = FetchModel(primitiveInstanceID);

    // 漏加=全体簇读第0页索引段
    // →顶点号乱拼→深度前置满天插入三角；2d-5悬案真凶，depth vert从未运行过故从未暴露）
    uint pageBytes = page * (128 * 1024);
    uint vertex = NaniteFetchU16(pageBytes + indicesBase + (indexOffset + gl_VertexIndex) * 2);

    // 段基址必须加pageBase（页内偏移当全局用=全体簇从第0页读位置→垃圾大三角铺满深度）
    uint pU32 = pageBase + (positionsBase / 4) + (positionOffset + vertex) * 3;
    vec4 pos = vec4(NaniteFetchF32(pU32 + 0), NaniteFetchF32(pU32 + 1), NaniteFetchF32(pU32 + 2), 1.0f);

    vec2 texCoord = vec2(0.0f);
    if(texCoordOffset != 0xFFFFFFFFu && texCoordsBase != 0u)
    {
        uint uU32 = pageBase + (texCoordsBase / 4) + (texCoordOffset + vertex) * 2;
        texCoord = vec2(NaniteFetchF32(uU32 + 0), NaniteFetchF32(uU32 + 1));
    }

    // ★刀5：材质=旁表列2（traversal合成期表2配方随簇烙定）——页票据区间扫描/FetchMaterialID
    // 覆盖域链退役（与gbuffer cluster vert逐行同构）
    uint materialID = CLUSTER_ROW_KEYS[0].pair[rowBase].y;   // @4：旁表列2语义保留

    OUT_TEXCOORD = texCoord;
    OUT_ID = materialID;

    gl_Position = CAMERA.viewProj * model * pos;
}
