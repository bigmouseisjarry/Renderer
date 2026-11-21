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

void main()
{
	uint objectID       = gl_InstanceCustomIndexEXT;
    uint triangleID    	= gl_PrimitiveID;
	vec3 barycentrics 	= vec3(1.0f - HIT_ATTRIBS.x - HIT_ATTRIBS.y, HIT_ATTRIBS.x, HIT_ATTRIBS.y);


    mat4 model          = FetchModel(objectID);
    uvec3 index         = FetchTriangleIndex(objectID, triangleID, barycentrics);
    uint vertex         = FetchVertex(objectID);
    vec4 pos            = FetchTrianglePos(vertex, index, barycentrics);
    vec3 worldNormal    = FetchWorldNormal(FetchTriangleNormal(vertex, index, barycentrics), model);
    vec4 worldTangent   = FetchWorldTangent(FetchTriangleTangent(vertex, index, barycentrics), model);
    vec3 color          = FetchTriangleColor(vertex, index, barycentrics);
    vec2 texCoord       = FetchTriangleTexCoord(vertex, index, barycentrics);
    vec4 worldPos       = model * pos; 

	Material material   = FetchMaterial(objectID);
    vec4 albedo         = FetchAlbedo(material, texCoord);
    vec3 emission       = FetchEmission(material);
    vec3 normal         = FetchNormal(material, texCoord, worldNormal, worldTangent);
    float roughness     = FetchRoughness(material, texCoord);
    float metallic      = FetchMetallic(material, texCoord);

    RAY_PAYLOAD.objectID = objectID;
    RAY_PAYLOAD.normal = worldNormal;
    RAY_PAYLOAD.albedo = albedo;
    RAY_PAYLOAD.worldPos = worldPos.xyz;
}
