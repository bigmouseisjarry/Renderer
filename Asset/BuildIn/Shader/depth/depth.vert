#version 460
#extension GL_GOOGLE_include_directive : enable

#include "include/common.glsl"

layout(location = 0) out vec2 OUT_TEXCOORD;
layout(location = 1) out uint OUT_ID;

// v2模型级钥匙走push常量；材质id=firstInstance白嫖gl_InstanceIndex
layout(push_constant) uniform MeshPushBlock {
    uint vertexID;
    uint indexID;
    uint primitiveInstanceID;
    uint _padding;
} MESH_PUSH;

void main()
{
    uint materialID     = gl_InstanceIndex;
    uint index          = gl_VertexIndex;    // 索引化绘制：IA已解析顶点号（严禁二次索引）
    uint vertex         = MESH_PUSH.vertexID;

    mat4 model          = FetchModel(MESH_PUSH.primitiveInstanceID);
    vec4 pos            = FetchVertexPos(vertex, index);
    vec2 texCoord       = FetchVertexTexCoord(vertex, index);

    OUT_TEXCOORD        = texCoord;
    OUT_ID              = materialID;

    gl_Position = CAMERA.viewProj * model * pos;
}


