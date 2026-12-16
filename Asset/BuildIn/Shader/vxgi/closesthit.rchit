#version 460
#extension GL_EXT_ray_tracing : enable
#extension GL_ARB_separate_shader_objects : enable
#extension GL_GOOGLE_include_directive : enable

#include "include/common.glsl"
#include "../clipmap/clipmap.glsl"

layout(push_constant) uniform vxgi_setting {
	ClipmapRegion region;
} SETTING;

layout(location = 0) rayPayloadInEXT Payload RAY_PAYLOAD;
hitAttributeEXT vec2 HIT_ATTRIBS;

// v2SBT record payload=RT记录行四件套（shaderRecordEXT直读）；
// 行0=哨兵=cluster过渡态legacy分流。★不带readonly（NonWritable/spirv-val滞后项）
layout(shaderRecordEXT, std430) buffer rt_record_row {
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
    uint materialID;
    // 哨兵OBJECTS legacy路径退役（OBJECTS.vertexID/indexID终删）——
    //   本pass默认关；激活时点=挂账#5（届时cluster命中走gl_ClusterIDNV管线内建+记录行路径，
    //   哨兵形态不再存在）。哨兵/未写行=discard（miss语义）
    if(RECORD.vertexID == 0xFFFFFFFFu)
    {
        index = uvec3(0u);      // 哨兵/未写行=结构性不可达（本pass默认关；激活=挂账#5），良性零值占位
        vertex = 0u;
        materialID = 0u;
    }
    else                                       // 摊平：payload直读（firstIndex修primitiveID=Section局部号bug）
    {
        uint base       = RECORD.firstIndex + triangleID * 3;
        index           = uvec3( INDICES[RECORD.indexID].index[base],
                                 INDICES[RECORD.indexID].index[base + 1],
                                 INDICES[RECORD.indexID].index[base + 2]);
        vertex          = RECORD.vertexID;
        materialID      = RECORD.materialID;
    }

    vec4 pos            = FetchTrianglePos(vertex, index, barycentrics);
    vec3 worldNormal    = FetchWorldNormal(FetchTriangleNormal(vertex, index, barycentrics), model);
    vec4 worldTangent   = FetchWorldTangent(FetchTriangleTangent(vertex, index, barycentrics), model);
    vec3 color          = FetchTriangleColor(vertex, index, barycentrics);
    vec2 texCoord       = FetchTriangleTexCoord(vertex, index, barycentrics);
    vec4 worldPos       = model * pos; 

	Material material   = FetchMaterialByID(materialID);    // v2记录行材质钥匙（哨兵分支=旧objectID桥值）
    vec4 albedo         = FetchAlbedo(material, texCoord);
    vec3 emission       = FetchEmission(material);
    vec3 normal         = FetchNormal(material, texCoord, worldNormal, worldTangent);
    float roughness     = FetchRoughness(material, texCoord);
    float metallic      = FetchMetallic(material, texCoord);

    RAY_PAYLOAD.primitiveInstanceID = primitiveInstanceID;
    RAY_PAYLOAD.normal = worldNormal;
    RAY_PAYLOAD.albedo = albedo;
    RAY_PAYLOAD.worldPos = worldPos.xyz;
}
