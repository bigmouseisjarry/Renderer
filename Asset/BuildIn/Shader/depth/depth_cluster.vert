#version 460
#extension GL_GOOGLE_include_directive : enable

#include "include/common.glsl"

layout(location = 0) out vec2 OUT_TEXCOORD;
layout(location = 1) out uint OUT_ID;

void main()
{
    uint clusterID      = MESH_CLUSTER_DRAW_INFOS_READ[0].slot[gl_InstanceIndex].clusterID;
    uint objectID       = MESH_CLUSTER_DRAW_INFOS_READ[0].slot[gl_InstanceIndex].objectID;
    uint indexOffset    = gl_VertexIndex + MESH_CLUSTERS.slot[clusterID].indexOffset;

    mat4 model          = FetchModel(objectID);
    uint index          = FetchIndex(objectID, indexOffset);
    uint vertex         = FetchVertex(objectID);
    vec4 pos            = FetchVertexPos(vertex, index);
    vec2 texCoord       = FetchVertexTexCoord(vertex, index);

    OUT_TEXCOORD        = texCoord;
    OUT_ID              = objectID;

    gl_Position = CAMERA.viewProj * model * pos;
}