#ifndef LIGHT_GLSL
#define LIGHT_GLSL

// cluster lighting 辅助函数////////////////////////////////////////////////////////////////////////////

uint FetchLightTileEntries(vec3 ndc, out uint lightCount, out uint binBit)
{
    vec2 screenPixPos   = FetchScreenPixPos(ndc.xy);
    uvec2 tileId        = uvec2(uint(screenPixPos.x / LIGHT_CLUSTER_GRID_SIZE),
                                uint(screenPixPos.y / LIGHT_CLUSTER_GRID_SIZE));
    // ：hit点投影落在屏幕边界时，(ndc*0.5+0.5)*W/H
    // 经浮点舍入可恰为W/H本身（2048/1152），除以tile尺寸得tileId=32/18越出一格；SolveDirectLightingPBS的严格
    // 离屏判定拦不住这类点（含略小于1.0的值）→在此钳位，所有按hit点投影取tile的调用者一并覆盖
    tileId              = min(tileId, uvec2(uint(LIGHT_CLUSTER_WIDTH) - 1u, uint(LIGHT_CLUSTER_HEIGHT) - 1u));

    float linearDepth   = LinearEyeDepth(ndc.z, CAMERA.near, CAMERA.far);
    uint binIdx         = min(uint(ZBIN_BIN_COUNT * log(linearDepth / CAMERA.near) / log(CAMERA.far / CAMERA.near)),
                              uint(ZBIN_BIN_COUNT) - 1u);    // 夹23——1u<<24会撞entry的index字段
    binBit              = 1u << binIdx;

    uint start          = (tileId.x + tileId.y * uint(LIGHT_CLUSTER_WIDTH)) * (ZBIN_LIGHTS_PER_TILE + 1u);
    lightCount          = min(TILE_LIGHTS.words[start], uint(ZBIN_LIGHTS_PER_TILE));   // 构建端已预截断，此处min=双保险
    return start + 1u;
}


// 阴影和衰减计算////////////////////////////////////////////////////////////////////////////

float PointLightFalloff(float dist, float radius)
{
	return pow(clamp(1.0f - pow(dist / radius, 4), 0.0, 1.0), 2) / (dist * dist + 1.0f);
}

struct SolvedLight
{
	vec3 dir;		// 表面指向灯
	vec3 end;		// 阴影射线终点（局部灯=灯位置；方向灯=pos+dir*MAX_RAY_TRACING_DISTANCE）
	vec3 radiance;	// 颜色×强度×距离衰减
	bool castShadow;	// 投影开关（解算时从radiance_type.w位域取好——外面不再解析原始结构体）
	uint type;		// 灯型（同上；当前零消费者，聚光刀起用）
};

SolvedLight SolveLight(LightStructGPU light, vec3 pos)
{
	SolvedLight s;
	vec3 toLight   = light.position_range.xyz - pos;
	float dist     = length(toLight);
	s.dir          = toLight / max(dist, 1e-5f);
	s.end          = light.position_range.xyz;
	s.radiance     = light.radiance_type.rgb * PointLightFalloff(dist, light.position_range.w);
	s.castShadow   = LightCastShadow(light);
	s.type         = LightType(light);
	return s;
}

SolvedLight SolveDirectionalLight(LightStructGPU light, vec3 pos)
{
	SolvedLight s;
	s.dir      = -normalize(light.mainDirection_id.xyz);
	s.end      = pos + s.dir * MAX_RAY_TRACING_DISTANCE;
	s.radiance = light.radiance_type.rgb;
	s.castShadow = LightCastShadow(light);
	s.type     = LightType(light);
	return s;
}

#define BegineLocalLightsLoop(ndc, pos) {\
	uint lightCount_, binBit_;\
	uint entryStart_ = FetchLightTileEntries(ndc, lightCount_, binBit_);\
	for(uint i_ = 0u; i_ < lightCount_; i_++)\
	{\
		uint entry_ = TILE_LIGHTS.words[entryStart_ + i_];\
		if((entry_ & binBit_) != 0u)\
		{\
			uint lightID_ = entry_ >> 24;\
			LightStructGPU light_ = LIGHTS.slot[lightID_];\
			SolvedLight light = SolveLight(light_, pos);

#define EndLocalLightsLoop }}}

#define BegineAllLocalLightsLoop(pos) {\
	uint dirCnt_ = LIGHTS.lightSetting.directionalLightCnt;\
	uint ptCnt_ = LIGHTS.lightSetting.pointLightCnt;\
	for(uint i_ = 0u; i_ < ptCnt_; i_++)\
	{\
		uint lightID_ = dirCnt_ + i_;\
		LightStructGPU light_ = LIGHTS.slot[lightID_];\
		SolvedLight light = SolveLight(light_, pos);

#define EndAllLocalLightsLoop }}

#define BegineDirectionalLightsLoop(pos) {\
	uint dirCnt_ = LIGHTS.lightSetting.directionalLightCnt;\
	for(uint i_ = 0u; i_ < dirCnt_; i_++)\
	{\
		uint lightID_ = i_;\
		LightStructGPU light_ = LIGHTS.slot[i_];\
		SolvedLight light = SolveDirectionalLight(light_, pos);

#define EndDirectionalLightsLoop }}


#if(ENABLE_RAY_TRACING != 0)	// 光追版本的光源阴影获取

float RTShadow(vec3 lightPos, vec4 worldPos, float bias)
{
    float shadow = 1.0f;
    vec3 L = normalize(lightPos - worldPos.xyz);
    shadow = RayQueryVisibility(worldPos.xyz + bias * L, lightPos, 0, INSTANCE_MASK_SHADOW_CASTER) ? 0.0f : 1.0f;

    return shadow;
}

vec3 SolveDirectLightingPBS(SurfaceInfo S, vec3 worldPos, vec3 V, float bias)
{
    vec3 result = vec3(0.0f);

    vec4 clip = CAMERA.viewProj * vec4(worldPos, 1.0f);
    bool offscreen = clip.w <= 0.0f;
    vec3 ndc = clip.xyz / max(clip.w, 1e-5f);
    if(!offscreen)
        offscreen = any(greaterThan(abs(ndc.xy), vec2(1.0f))) || ndc.z > 1.0f || ndc.z < 0.0f;

    if(!offscreen)
    {
        BegineLocalLightsLoop(ndc, worldPos);
        {
            vec3 lres = PBS(PBS_FULLY, S, light.dir, light.radiance, V);
            if(any(greaterThan(lres, vec3(0.0f))) && light.castShadow)
                lres *= RTShadow(light.end, vec4(worldPos, 1.0f), 0.0f);
            result += lres;
        }
        EndLocalLightsLoop;
    }
    else
    {
        BegineAllLocalLightsLoop(worldPos);
        {
            vec3 lres = PBS(PBS_FULLY, S, light.dir, light.radiance, V);
            if(any(greaterThan(lres, vec3(0.0f))) && light.castShadow)
                lres *= RTShadow(light.end, vec4(worldPos, 1.0f), 0.0f);
            result += lres;
        }
        EndAllLocalLightsLoop;
    }

    BegineDirectionalLightsLoop(worldPos);
    {
        vec3 lres = PBS(PBS_FULLY, S, light.dir, light.radiance, V);
        if(any(greaterThan(lres, vec3(0.0f))) && light.castShadow)
            lres *= RTShadow(light.end, vec4(worldPos, 1.0f), bias);
        result += lres;
    }
    EndDirectionalLightsLoop;

    return result;
}

#endif

#endif
