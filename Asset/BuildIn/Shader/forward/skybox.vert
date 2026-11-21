#version 460
#extension GL_GOOGLE_include_directive : enable

#include "include/common.glsl"

layout(location = 0) out vec3 OUT_CUBE_SAMPLE_VECTOR;
layout(location = 1) out flat uint OUT_ID;

void main() 
{
    uint objectID           = gl_InstanceIndex;
    uint indexOffset        = gl_VertexIndex;

    mat4 model              = FetchModel(objectID);
    uint index              = FetchIndex(objectID, indexOffset);
    uint vertex             = FetchVertex(objectID);
    vec4 pos                = FetchVertexPos(vertex, index);
    
    OUT_CUBE_SAMPLE_VECTOR  = pos.xyz;
    OUT_ID                  = objectID;

    gl_Position = CAMERA.viewProj * model * pos;
}


