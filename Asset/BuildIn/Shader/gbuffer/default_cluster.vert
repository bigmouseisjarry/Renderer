#version 460
#extension GL_GOOGLE_include_directive : enable

#include "include/common.glsl"

layout(location = 0) out vec4 OUT_POSITION;
layout(location = 1) out vec4 OUT_PREV_POSITION;
layout(location = 2) out vec3 OUT_VERTEX_COLOR;
layout(location = 3) out vec2 OUT_TEXCOORD;
layout(location = 4) out vec3 OUT_NORMAL;
layout(location = 5) out vec4 OUT_TANGENT;
layout(location = 6) out flat uint OUT_ID;

const vec3 inspectColors[7] = {
	vec3(1.0f, 0.0f, 0.0f),
	vec3(0.0f, 1.0f, 0.0f),
	vec3(0.0f, 0.0f, 1.0f),
	vec3(1.0f, 1.0f, 0.0f),
	vec3(1.0f, 0.0f, 1.0f),
	vec3(0.0f, 1.0f, 1.0f),
	vec3(1.0f, 1.0f, 1.0f)
};

void main() 
{
    uint clusterID      = MESH_CLUSTER_DRAW_INFOS_READ[0].slot[gl_InstanceIndex].clusterID;
    uint objectID       = MESH_CLUSTER_DRAW_INFOS_READ[0].slot[gl_InstanceIndex].objectID;
    uint indexOffset    = gl_VertexIndex + MESH_CLUSTERS.slot[clusterID].indexOffset;

    mat4 model          = FetchModel(objectID);
    mat4 prevModel      = FetchPrevModel(objectID);
    uint index          = FetchIndex(objectID, indexOffset);
    uint vertex         = FetchVertex(objectID);
    vec4 pos            = FetchVertexPos(vertex, index);
    vec3 worldNormal    = FetchWorldNormal(FetchVertexNormal(vertex, index), model);
    vec4 worldTangent   = FetchWorldTangent(FetchVertexTangent(vertex, index), model);
    vec3 color          = FetchVertexColor(vertex, index);
    vec2 texCoord       = FetchVertexTexCoord(vertex, index);

    OUT_POSITION        = model * pos;
    OUT_PREV_POSITION   = prevModel * pos;
    // OUT_VERTEX_COLOR           = color;
    OUT_TEXCOORD        = texCoord;
    OUT_NORMAL          = worldNormal;
    OUT_TANGENT         = worldTangent;
    OUT_ID              = objectID;

    if(GLOBAL_SETTING.clusterInspectMode == 0)  OUT_VERTEX_COLOR = color;
    if(GLOBAL_SETTING.clusterInspectMode == 1)  OUT_VERTEX_COLOR = inspectColors[clusterID % 7];           // cluster索引
    if(GLOBAL_SETTING.clusterInspectMode == 2)  OUT_VERTEX_COLOR = inspectColors[(indexOffset / 3) % 7];   // 三角面索引
    if(GLOBAL_SETTING.clusterInspectMode == 3)  OUT_VERTEX_COLOR = inspectColors[clusterID % 7] * vec3(((indexOffset / 3) % 7) / 7.0f * 0.8f + 0.2f);   // 三角面索引
    
    gl_Position = CAMERA.viewProj * model * pos;
}


