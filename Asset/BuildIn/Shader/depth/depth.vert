#version 460
#extension GL_GOOGLE_include_directive : enable

#include "include/common.glsl"

layout(location = 0) out vec2 OUT_TEXCOORD;
layout(location = 1) out uint OUT_ID;

void main()
{
    uint objectID       = gl_InstanceIndex;
    uint indexOffset    = gl_VertexIndex;

    mat4 model          = FetchModel(objectID);
    uint index          = FetchIndex(objectID, indexOffset);
    uint vertex         = FetchVertex(objectID);
    vec4 pos            = FetchVertexPos(vertex, index);
    vec2 texCoord       = FetchVertexTexCoord(vertex, index);

    OUT_TEXCOORD        = texCoord;
    OUT_ID              = objectID;

    gl_Position = CAMERA.viewProj * model * pos;
}


