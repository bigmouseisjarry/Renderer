#include "../../include/set2/set2.glsl"
#include "../../include/set0/set0.glsl"
#include "../../include/sky.glsl"
#include "../../include/coordinate.glsl"
#include "../../include/screen.glsl"
#include "../../include/sampler.glsl"
#include "../../include/pbs.glsl"
#include "../../include/gbuffer.glsl"
#include "../../include/ray_query.glsl"
#include "../../include/light.glsl"
#include "../../include/reprojection.glsl"
#include "../../include/gizmo.glsl"
#include "../../include/surface_cache.glsl"
#define NUM_NEIGHBORS 4
#include "reservoir.glsl"


// 刀②2c：pHat全PBS化——SolveLight+PBS_FULLY（PointLighting F0薄壳退役；增量=AO修正/transparent
// 折减，与deferred①同口径）。pHat不含影语义保持（可见性复用单独测阴影）
vec3 EvaluatePHatFull(uint lightID, SurfaceInfo S, vec3 worldPos)
{
	if(lightID == LIGHT_ID_INVALID) return vec3(0.0f);

	vec3 V = normalize(CAMERA.pos.xyz - worldPos);

	SolvedLight light = SolveLight(LIGHTS.slot[lightID], worldPos);
	return PBS(PBS_FULLY, S, light.dir, light.radiance, V);
}

float EvaluatePHat(uint lightID, SurfaceInfo S, vec3 worldPos)
{
	return 	RGBtoLuminance(EvaluatePHatFull(lightID, S, worldPos));
}

// 刀②2c：DI四张rgba8副本 + 全局gnormalAO槽 → 权威DecodeGBuffer构造
// （消费文件需声明 GL_EXT_samplerless_texture_functions——gnormalAO走texelFetch）
SurfaceInfo FetchRestirDISurface(ivec2 pixel)
{
	return DecodeGBuffer(imageLoad(RESTIR_DI_GBUFFER_DIFFUSE, pixel),
						 imageLoad(RESTIR_DI_GBUFFER_NORMAL, pixel),
						 imageLoad(RESTIR_DI_GBUFFER_EMISSION, pixel),
						 texelFetch(G_BUFFER_GEOMETRIC_NORMAL_AO, pixel, 0),
						 imageLoad(RESTIR_DI_GBUFFER_SPECF0, pixel));
}
float HitDistance(uint lightID, vec3 worldPos)
{
	if(lightID == LIGHT_ID_INVALID) return 0.0f;	

    LightStructGPU pointLight = LIGHTS.slot[lightID];

    float pointDistance = length(worldPos.xyz - pointLight.position_range.xyz);
	return pointDistance;
}
