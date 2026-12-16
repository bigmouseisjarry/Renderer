#version 460
#extension GL_EXT_ray_tracing : enable
#extension GL_ARB_separate_shader_objects : enable
#extension GL_GOOGLE_include_directive : enable

#include "include/common.glsl"
#include "clipmap.glsl"

layout(location = 0) rayPayloadInEXT vec3 HIT_VALUE;
hitAttributeEXT vec2 HIT_ATTRIBS;

// v2SBT record payload=RT记录行四件套（shaderRecordEXT直读）；
// 行0=哨兵=cluster过渡态legacy分流。★不带readonly（NonWritable/spirv-val滞后项）
layout(shaderRecordEXT, std430) buffer rt_record_row {
    uint vertexID;
    uint indexID;
    uint firstIndex;
    uint materialID;
} RECORD;


vec4 SampleVoxel(vec4 worldPos)
{
    int mipLevel = FetchClipmapMipLevel(VXGI_CLIPMAP_BUFFER.clipmapInfo, worldPos.xyz);
	ClipmapLevel clipmapLevel = VXGI_CLIPMAP_BUFFER.clipmapInfo.levels[mipLevel];

    // 采样体素
    vec3 direction = normalize(gl_WorldRayDirectionEXT);
    ivec3 layers = FetchClipmapLayers(direction);
    vec3 weight = direction * direction;
    // vec3 weight = vec3(1.0f);
    vec4 outColor = vec4(0.0f);
    float totalWeight = 0.0f;
    for(int i = 0; i < 3; i++)
    {
        vec4 color = imageLoad(VXGI_CLIPMAP, FetchClipmapSampleCoord(clipmapLevel, worldPos.xyz, layers[i]));
        if(color.a > 0.001)
        {
            outColor += color * weight[i];
            totalWeight += weight[i];
        }
    }
    if(totalWeight > 0.001) outColor /= totalWeight;    

    return outColor;
}

void main()
{
    uint primitiveInstanceID       = gl_InstanceCustomIndexEXT;
    uint triangleID    	= gl_PrimitiveID;
	vec3 barycentrics 	= vec3(1.0f - HIT_ATTRIBS.x - HIT_ATTRIBS.y, HIT_ATTRIBS.x, HIT_ATTRIBS.y);

    mat4 model          = FetchModel(primitiveInstanceID);

    uvec3 index;
    uint vertex;
    // 哨兵OBJECTS legacy路径退役（OBJECTS.vertexID/indexID终删）——
    //   本pass默认关；激活时点=挂账#5（届时cluster命中走gl_ClusterIDNV管线内建+记录行路径，
    //   哨兵形态不再存在）。哨兵/未写行=discard（miss语义）
    if(RECORD.vertexID == 0xFFFFFFFFu)
    {
        index = uvec3(0u);      // 哨兵/未写行=结构性不可达（本pass默认关；激活=挂账#5），良性零值占位
        vertex = 0u;
    }
    else                                       // 摊平：payload直读（只要几何，材质不消费）
    {
        uint base       = RECORD.firstIndex + triangleID * 3;
        index           = uvec3( INDICES[RECORD.indexID].index[base],
                                 INDICES[RECORD.indexID].index[base + 1],
                                 INDICES[RECORD.indexID].index[base + 2]);
        vertex          = RECORD.vertexID;
    }

    vec4 pos            = FetchTrianglePos(vertex, index, barycentrics);
    vec4 worldPos       = model * pos; 

    // vec3 worldPos = gl_WorldRayOriginEXT + gl_WorldRayDirectionEXT * gl_HitTEXT;    // 精度不高

    vec4 outColor = SampleVoxel(worldPos);

    // vec4 colors[6] = {
	// 	imageLoad(VXGI_CLIPMAP, FetchClipmapSampleCoord(clipmapLevel, worldPos, 0)),
	// 	imageLoad(VXGI_CLIPMAP, FetchClipmapSampleCoord(clipmapLevel, worldPos, 1)),
	// 	imageLoad(VXGI_CLIPMAP, FetchClipmapSampleCoord(clipmapLevel, worldPos, 2)),
	// 	imageLoad(VXGI_CLIPMAP, FetchClipmapSampleCoord(clipmapLevel, worldPos, 3)),
	// 	imageLoad(VXGI_CLIPMAP, FetchClipmapSampleCoord(clipmapLevel, worldPos, 4)),
	// 	imageLoad(VXGI_CLIPMAP, FetchClipmapSampleCoord(clipmapLevel, worldPos, 5)),
	// };
    
    HIT_VALUE = outColor.rgb;
}
