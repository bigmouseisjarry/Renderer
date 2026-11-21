#ifndef RAY_QUERY_GLSL
#define RAY_QUERY_GLSL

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
    uint  objectID;         // 实例自定义索引（surface cache回退/调试）
};

bool RayQueryCore(vec3 from, vec3 to, float minDist, uint cullMask,
                         out uint objectID, out uint triangleID, out vec3 barycentrics,
                         out float dist, out vec3 dir)
{
    objectID      = 0;
    triangleID    = 0;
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
    objectID            = rayQueryGetIntersectionInstanceCustomIndexEXT(query, true);
    triangleID          = rayQueryGetIntersectionPrimitiveIndexEXT(query, true);
    barycentrics        = vec3(1.0f - hitAttribute.x - hitAttribute.y, hitAttribute.x, hitAttribute.y);
    dist                = rayQueryGetIntersectionTEXT(query, true);
    return true;
}

// 可见性（阴影/遮挡）射线：任意命中即true，不解包几何
bool RayQueryVisibility(vec3 from, vec3 to, float minDist, uint cullMask)
{
    uint objectID; uint triangleID; vec3 barycentrics; float dist; vec3 dir;
    return RayQueryCore(from, to, minDist, cullMask, objectID, triangleID, barycentrics, dist, dir);
}



// 全量命中：traversal+几何解包+材质直构（贴图采样/金属度拆分/虹彩按入射射线方向烘焙=每射线冻结近似）
// miss返回false——天空/远景语义由调用侧决定，不埋进基础设施
bool RayQueryHitSurface(vec3 from, vec3 to, float minDist, uint cullMask, out RayHitSurface hit)
{
    uint objectID; uint triangleID; vec3 barycentrics; float dist; vec3 dir;
    if (!RayQueryCore(from, to, minDist, cullMask, objectID, triangleID, barycentrics, dist, dir))
        return false;

    mat4 model          = FetchModel(objectID);
    uvec3 index         = FetchTriangleIndex(objectID, triangleID, barycentrics);
    uint vertex         = FetchVertex(objectID);
    vec3 worldNormal    = FetchWorldNormal(FetchTriangleNormal(vertex, index, barycentrics), model);
    vec4 worldTangent   = FetchWorldTangent(FetchTriangleTangent(vertex, index, barycentrics), model);
    vec3 vColor         = FetchTriangleColor(vertex, index, barycentrics);
    vec2 texCoord       = FetchTriangleTexCoord(vertex, index, barycentrics);

    vec3 hitPos         = from + dir * (minDist + dist);

    hit.surface         = GetSurfaceInfo(objectID, texCoord, hitPos, worldNormal, worldTangent, vColor, true, -dir);
    hit.pos             = hitPos;
    hit.dist            = dist;
    hit.objectID        = objectID;
    return true;
}

#endif

#endif
