#version 460
#extension GL_GOOGLE_include_directive : enable

#include "include/common.glsl"

layout(location = 0) out vec3 OUT_CUBE_SAMPLE_VECTOR;
layout(location = 1) out flat uint OUT_ID;

// v2模型级钥匙走push常量；材质id=firstInstance白嫖gl_InstanceIndex（frag不消费ID）
layout(push_constant) uniform MeshPushBlock {
    uint vertexID;
    uint indexID;
    uint primitiveInstanceID;
    uint _padding;
} MESH_PUSH;

void main()
{
    uint materialID         = gl_InstanceIndex;
    uint index              = gl_VertexIndex;                                          // 索引化绘制：IA已解析顶点号（严禁二次索引）
    uint vertex             = MESH_PUSH.vertexID;

    mat4 model              = FetchModel(MESH_PUSH.primitiveInstanceID);
    vec4 pos                = FetchVertexPos(vertex, index);

    OUT_CUBE_SAMPLE_VECTOR  = pos.xyz;
    OUT_ID                  = materialID;

    gl_Position = CAMERA.viewProj * model * pos;
    gl_Position.z = gl_Position.w;   // 推远：深度精确1.0=clear值——下游"depth==1.0=天空"判等族契约基石（0.9999w方案已否决：深度≠1.0破判等，大面积黑）
}


