// ★RT切割投影数学（12-05刀a）——UE CalculateReferenceErrorCS的双投影函数x分量直翻。
// 依赖：本include必须在CAMERA（set1）定义之后引入——函数只读CAMERA.pos/front/near。
//
// 误差语义（UE NaniteRayTracing.usf:503-556 CalculateReferenceErrorCS）：
//   Error = ProjectedEdgeScaleMin(...) / uniformScale / lodScale，再钳质量档：
//     屏内: max(Error, MinCutError=0.0)          （r.RayTracing.Nanite.MinCutError）
//     画外: max(Error, OffscreenMinCutError=4.0) （r.RayTracing.Nanite.Offscreen.MinCutError）
//   Error=允许误差预算：走树门= cardError < maxParentLODError[s]（UE reference分支usf:303直翻，
//   小=苛求=细）。消费端（TLASUpdatePass内rt_cut_error.comp）负责分类+钳档+归约，本文件只给投影。
//
// 注：cluster_cull.comp:34 存有同款可见路径副本（光栅DFS持续使用）——两处共存是有意的
// （刀b只退役traversal薄顶盖段，光栅侧零触碰；不为此抽伞头）。

// ——可见路径（=cluster_cull.comp ProjectedEdgeScaleMin同款；UE NaniteClusterCulling.usf:233 x分量）——
// 返回球近边视距×角（世界单位）：越小=越近=越苛求。近平面穿插防御同UE。
float CutProjectedEdgeScaleMin(vec3 worldCenter, float radius)
{
    vec3 c = worldCenter - CAMERA.pos.xyz;          // 相机系（CAMERA.pos=世界相机位）
    float Z = dot(CAMERA.front, c);
    float X = sqrt(max(0.0f, dot(c, c) - Z * Z));
    float DistToTSq = dot(c, c) - radius * radius;
    float DistToT = sqrt(max(0.0f, DistToTSq));
    float ScaleToUnit = dot(c, c) > 0.0f ? 1.0f / dot(c, c) : 0.0f;

    float By = (radius * X + DistToT * Z) * ScaleToUnit;
    float Ty = (-radius * X + DistToT * Z) * ScaleToUnit;

    float ZNear = CAMERA.near;
    float H = ZNear - Z;
    if(DistToTSq < 0.0f || By * DistToT < ZNear)
    {
        float Bx = max(X - sqrt(max(0.0f, radius * radius - H * H)), 0.0f);
        By = ZNear * inversesqrt(Bx * Bx + ZNear * ZNear);
    }
    if(DistToTSq < 0.0f || Ty * DistToT < ZNear)
    {
        float Tx = X + sqrt(max(0.0f, radius * radius - H * H));
        Ty = ZNear * inversesqrt(Tx * Tx + ZNear * ZNear);
    }

    float MinZ = max(Z - radius, ZNear);
    if(Z + radius > ZNear)
        return MinZ * Ty;
    return 0.0f;
}

// ——画外路径（UE NaniteRayTracing.usf:161-206 GetProjectedEdgeScales_Offscreen x分量直翻）——
// 与可见路径三处结构差：Z=全欧氏距离（不看ViewForward——"距离×贴脸度"度量）；
// By=Ty=DistToT/Z（无X项——不辨横向偏移）；贴脸保护By=1。正背后(Z+radius≤ZNear)返回0
// （距离门失效→退钳档4.0，UE同语义）。
float CutProjectedEdgeScaleMinOffscreen(vec3 worldCenter, float radius)
{
    vec3 c = worldCenter - CAMERA.pos.xyz;
    float DistToClusterSq = dot(c, c);
    float Z = sqrt(DistToClusterSq);
    float ZNear = CAMERA.near;

    float DistToTSq = DistToClusterSq - radius * radius;
    float DistToT = sqrt(max(0.0f, DistToTSq));
    float ScaleToUnit = Z > 0.0f ? 1.0f / Z : 0.0f;
    float By = DistToT * ScaleToUnit;
    float Ty = DistToT * ScaleToUnit;

    float H = ZNear - Z;
    if(DistToTSq < 0.0f || By * DistToT < ZNear)
        By = 1.0f;                                  // 贴脸保护
    if(DistToTSq < 0.0f || Ty * DistToT < ZNear)
    {
        float Tx = sqrt(max(0.0f, radius * radius - H * H));
        Ty = ZNear * inversesqrt(Tx * Tx + ZNear * ZNear);
    }

    float MinZ = max(Z - radius, ZNear);
    if(Z + radius > ZNear)
        return MinZ * Ty;
    return 0.0f;                                    // 相机正背后
}
