#version 460
#extension GL_EXT_ray_tracing : enable
#extension GL_ARB_separate_shader_objects : enable
#extension GL_GOOGLE_include_directive : enable

#include "include/common.glsl"

layout(push_constant) uniform ray_trace_base_setting {
	uint mode;
} RAY_TRACE_BASE_SETTING;

layout(location = 0) rayPayloadInEXT vec3 HIT_VALUE;
hitAttributeEXT vec2 HIT_ATTRIBS;

// v2SBT record payload=RT记录行四件套——固定功能已按 基行+gl_GeometryIndexEXT
// 索引record，payload随命中直达（shaderRecordEXT零寻址）；行0=哨兵（全0xFFFFFFFF）=cluster过渡态
// legacy分流（OBJECTS直读：cluster单geometry BLAS的primitiveID本就全局正确）
layout(shaderRecordEXT, std430) buffer rt_record_row {   // readonly会在块上生成NonWritable装饰，spirv-val对ShaderRecordBufferKHR不认（滞后项）
    uint vertexID;
    uint indexID;
    uint firstIndex;
    uint materialID;
} RECORD;

void main()
{
	uint primitiveInstanceID       = gl_InstanceCustomIndexEXT;
    uint triangleID    	= gl_PrimitiveID;
	vec3 barycentrics 	= vec3(1.0f - HIT_ATTRIBS.x - HIT_ATTRIBS.y, HIT_ATTRIBS.x, HIT_ATTRIBS.y);

    mat4 model          = FetchModel(primitiveInstanceID);

    uvec3 index;
    uint vertex;
    Material material;
    // 哨兵OBJECTS legacy路径退役（OBJECTS.vertexID/indexID终删）——
    //   本pass默认关；激活时点=挂账#5（届时cluster命中走gl_ClusterIDNV管线内建+记录行路径，
    //   哨兵形态不再存在）。哨兵/未写行=discard（miss语义）
    if(RECORD.vertexID == 0xFFFFFFFFu)
    {
        index = uvec3(0u);      // 哨兵/未写行=结构性不可达（本pass默认关；激活=挂账#5），良性零值占位
        vertex = 0u;
    }
    else                                       // 摊平：payload直读（firstIndex修primitiveID=Section局部号bug）
    {
        uint base       = RECORD.firstIndex + triangleID * 3;
        index           = uvec3( INDICES[RECORD.indexID].index[base],
                                 INDICES[RECORD.indexID].index[base + 1],
                                 INDICES[RECORD.indexID].index[base + 2]);
        vertex          = RECORD.vertexID;
        material        = FetchMaterialByID(RECORD.materialID);    // 段材质（收集时按组件材质解析）
    }

    vec4 pos            = FetchTrianglePos(vertex, index, barycentrics);
    vec3 worldNormal    = FetchWorldNormal(FetchTriangleNormal(vertex, index, barycentrics), model);
    vec4 worldTangent   = FetchWorldTangent(FetchTriangleTangent(vertex, index, barycentrics), model);
    vec3 color          = FetchTriangleColor(vertex, index, barycentrics);
    vec2 texCoord       = FetchTriangleTexCoord(vertex, index, barycentrics);
    vec4 worldPos       = model * pos;


    vec4 albedo         = FetchAlbedo(material, texCoord);
    vec3 emission       = FetchEmission(material);
    vec3 normal         = FetchNormal(material, texCoord, worldNormal, worldTangent);
    float roughness     = FetchRoughness(material, texCoord);
    float metallic      = FetchMetallic(material, texCoord);

    if(material.useVertexColor != 0)
        albedo.xyz *= color.xyz;

	float dist = length(worldPos.xyz - gl_WorldRayOriginEXT);

	if(RAY_TRACE_BASE_SETTING.mode == 0) HIT_VALUE = albedo.xyz;
	if(RAY_TRACE_BASE_SETTING.mode == 1) HIT_VALUE = (normal.xyz + 1.0f) / 2.0f;
	if(RAY_TRACE_BASE_SETTING.mode == 2) HIT_VALUE = vec3(roughness, metallic, 0.0f);
	if(RAY_TRACE_BASE_SETTING.mode == 3) HIT_VALUE = worldPos.xyz;
	if(RAY_TRACE_BASE_SETTING.mode == 4) HIT_VALUE = vec3(dist / CAMERA.far);


    // 原FetchSurfaceCacheData/Lighting + mode5-9可视化分支
    //   （surface cache=经典几何RT间接光缓存，生产路径只用mode0-4，随SC一并退役；考古见1daa5b3）


}
