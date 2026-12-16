#ifndef RAY_QUERY_GLSL
#define RAY_QUERY_GLSL

// set声明各归其头（set2.glsl含set1链，家族common首行include，
// 恒先于此文件进作用域）——此处只留查询函数族
// 页解包共享头（NaniteUnpackRow族——NANITE_PAGES声明在set2.glsl已进作用域；命中侧属性就地λ插值）
#include "../Geometry/page_fetch.glsl"

#if(ENABLE_RAY_TRACING != 0)


// instance mask位规划（与RHI侧RHIAccelerationStructureInstanceMaskBits一致，TLAS构建侧按材质填充；
// Ray Mask Culling语义=instance.mask & cullMask == 0则丢弃交点）
#define INSTANCE_MASK_SCENE          (1u << 0)      // bit0=场景/GI可见
#define INSTANCE_MASK_SHADOW_CASTER  (1u << 1)      // bit1=阴影投射体（材质CastShadow）

struct RayHitSurface
{
    SurfaceInfo surface;    // 材质直构全量（GetSurfaceInfo：烘焙F0+specF/真tangent/AO贴图/ior/dinc全套）
    vec3  pos;              // 世界命中点（射线参数化：from + dir*(minDist+t)）
    float dist;             // 命中距离t
    uint  primitiveInstanceID;         // 实例自定义索引（surface cache回退/调试）
};

bool RayQueryCore(vec3 from, vec3 to, float minDist, uint cullMask,
                         out uint primitiveInstanceID, out uint triangleID, out uint recordOffset, out uint geometryID,
                         out uint clusterID, out vec3 barycentrics, out float dist, out vec3 dir)
{
    primitiveInstanceID      = 0;
    triangleID    = 0;
    recordOffset  = 0;
    geometryID    = 0;
    clusterID     = 0xFFFFFFFFu;    // 0xFFFFFFFF=非CLAS命中（case A/天空——OpRayQueryGetIntersectionClusterIdNV对非cluster AS返回-1）
    barycentrics  = vec3(0.0f);
    dist          = 0.0f;
    dir           = vec3(0.0f, 0.0f, 1.0f);

    float tmin = MIN_RAY_TRACING_DISTANCE;
    float tmax = max(length(to - from) - minDist - 1e-3, tmin);
    dir = normalize(to - from);

    rayQueryEXT query;
    rayQueryInitializeEXT(
        query,
        TLAS,
        gl_RayFlagsOpaqueEXT,
        cullMask,
        from + dir * minDist,
        tmin,
        dir,
        tmax);

    rayQueryProceedEXT(query);

    if (rayQueryGetIntersectionTypeEXT(query, true) == gl_RayQueryCommittedIntersectionNoneEXT)
        return false;

    vec2 hitAttribute   = rayQueryGetIntersectionBarycentricsEXT(query, true);
    primitiveInstanceID            = rayQueryGetIntersectionInstanceCustomIndexEXT(query, true);
    triangleID          = rayQueryGetIntersectionPrimitiveIndexEXT(query, true);
    // v2记录行双钥匙——基行从instance的SBT偏移白嫖（当初问答"行号白嫖"的落点，
    // OBJECTS不掺和）；geometryIndex=Section号（多geometry BLAS下primitiveID是Section局部号）
    recordOffset        = rayQueryGetIntersectionInstanceShaderBindingTableRecordOffsetEXT(query, true);
    geometryID          = rayQueryGetIntersectionGeometryIndexEXT(query, true);
    clusterID           = rayQueryGetIntersectionClusterIdNV(query, true);   // CLAS命中=打包页引用{page:16,clusterInPage:16}，非CLAS=-1（op5345，残留疑问5四重验证）
    barycentrics        = vec3(1.0f - hitAttribute.x - hitAttribute.y, hitAttribute.x, hitAttribute.y);
    dist                = rayQueryGetIntersectionTEXT(query, true);
    return true;
}

// 可见性（阴影/遮挡）射线：任意命中即true，不解包几何
bool RayQueryVisibility(vec3 from, vec3 to, float minDist, uint cullMask)
{
    uint primitiveInstanceID; uint triangleID; uint recordOffset; uint geometryID; uint clusterID; vec3 barycentrics; float dist; vec3 dir;
    return RayQueryCore(from, to, minDist, cullMask, primitiveInstanceID, triangleID, recordOffset, geometryID, clusterID, barycentrics, dist, dir);
}



// 全量命中：traversal+几何解包+材质直构（贴图采样/金属度拆分/虹彩按入射射线方向烘焙=每射线冻结近似）
// miss返回false——天空/远景语义由调用侧决定，不埋进基础设施
// v2记录行=RT_RECORDS[基行+geometryIndex]直取
// 三分支=clusterID（nanite页解包+票据材质，RT/光栅同切割）→记录行（case A摊平）→
//   哨兵legacy（OBJECTS.vertexID/indexID终删，残余=防御性miss）
bool RayQueryHitSurface(vec3 from, vec3 to, float minDist, uint cullMask, out RayHitSurface hit)
{
    uint primitiveInstanceID; uint triangleID; uint recordOffset; uint geometryID; uint clusterID; vec3 barycentrics; float dist; vec3 dir;
    if (!RayQueryCore(from, to, minDist, cullMask, primitiveInstanceID, triangleID, recordOffset, geometryID, clusterID, barycentrics, dist, dir))
        return false;

    mat4 model          = FetchModel(primitiveInstanceID);

    vec3 localNormal; vec4 localTangent; vec3 vColor; vec2 texCoord; uint materialID;
    uvec3 index;
    uint vertex;
    RTRecord record     = RT_RECORDS.slot[recordOffset + geometryID];
    if(clusterID != 0xFFFFFFFFu)            // nanite CLAS命中：页解包（属性就地λ插值）+票据材质
    {
        NaniteRowInfo info  = NaniteUnpackRow(clusterID);
        uint tri            = min(triangleID, info.triangleCountReal - 1u);   // CLAS只建真实三角域（ghost不进build），防御clamp

        uint v0 = NaniteFetchIndex(info, tri, 0u);
        uint v1 = NaniteFetchIndex(info, tri, 1u);
        uint v2 = NaniteFetchIndex(info, tri, 2u);
        // λ插值（barycentrics来自射线查询硬件=与resolve解析边函数同构的透视校正口径）
        localNormal = barycentrics.x * NaniteFetchNormal(info, v0) + barycentrics.y * NaniteFetchNormal(info, v1) + barycentrics.z * NaniteFetchNormal(info, v2);
        localTangent= barycentrics.x * NaniteFetchTangent(info, v0) + barycentrics.y * NaniteFetchTangent(info, v1) + barycentrics.z * NaniteFetchTangent(info, v2);
        vColor      = barycentrics.x * NaniteFetchColor(info, v0) + barycentrics.y * NaniteFetchColor(info, v1) + barycentrics.z * NaniteFetchColor(info, v2);
        texCoord    = barycentrics.x * NaniteFetchTexCoord(info, v0) + barycentrics.y * NaniteFetchTexCoord(info, v1) + barycentrics.z * NaniteFetchTexCoord(info, v2);

        uint section    = NaniteFetchSection(info, tri);
        // ★刀5：FetchMaterialID（覆盖域平铺表）退役——命中材质=A行表1票→col1（深度栏=Op||Ma最全
        // raster列，masked段可达；nanite段恒两栏有效）→cell→配方材质。cell INVALID兜底=材质0
        uint comp       = PRIMITIVE_INSTANCES.instances[primitiveInstanceID].primitiveIndex;
        PrimitiveRow ncomp = PRIMITIVES.primitives[comp];
        uint vcell      = BIN_VERDICT_TABLE.cells[ncomp.binTableOffset + 1u * MAX_SECTION_COUNT_PER_COMPONENT + section];
        materialID      = (vcell != 0xFFFFu) ? BIN_RECIPE_TABLE.recipes[vcell].materialID : 0u;
    }
    else if(record.vertexID != 0xFFFFFFFFu) // 摊平：记录行直读（firstIndex修primitiveID=Section局部号bug）
    {
        uint base       = record.firstIndex + triangleID * 3;
        index           = uvec3( INDICES[record.indexID].index[base],
                                 INDICES[record.indexID].index[base + 1],
                                 INDICES[record.indexID].index[base + 2]);
        vertex          = record.vertexID;
        materialID      = record.materialID;    // 段材质（收集时按组件材质解析，与光栅口径一致）

        localNormal     = FetchTriangleNormal(vertex, index, barycentrics);
        localTangent    = FetchTriangleTangent(vertex, index, barycentrics);
        vColor          = FetchTriangleColor(vertex, index, barycentrics);
        texCoord        = FetchTriangleTexCoord(vertex, index, barycentrics);
    }
    else                                    // OBJECTS.vertexID/indexID终删，
        return false;                       //   读者清零）——残余可达=结构性不可达（非cluster命中必有有效记录行），防御性miss

    vec3 worldNormal    = FetchWorldNormal(localNormal, model);
    vec4 worldTangent   = FetchWorldTangent(localTangent, model);

    vec3 hitPos         = from + dir * (minDist + dist);

    hit.surface         = GetSurfaceInfo(materialID, texCoord, hitPos, worldNormal, worldTangent, vColor, true, -dir);
    hit.pos             = hitPos;
    hit.dist            = dist;
    hit.primitiveInstanceID        = primitiveInstanceID;
    return true;
}

#endif

#endif
