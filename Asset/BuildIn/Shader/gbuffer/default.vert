#version 460
#extension GL_GOOGLE_include_directive : enable

#include "include/common.glsl"

layout(location = 0) out vec4 OUT_POSITION;
layout(location = 1) out vec4 OUT_PREV_POSITION;
layout(location = 2) out vec3 VIS_OUT_COLOR;
layout(location = 3) out vec2 OUT_TEXCOORD;
layout(location = 4) out vec3 OUT_NORMAL;
layout(location = 5) out vec4 OUT_TANGENT;
layout(location = 6) out flat uint OUT_ID;
layout(location = 7) out flat uint OUT_PRIMITIVE_INSTANCE_ID;    // 真objectID（GBuffer身份附件用；IN_ID已改材质id）

// v2模型级钥匙走push常量（绑IB时逐模型推送）；材质id=firstInstance白嫖gl_InstanceIndex
layout(push_constant) uniform MeshPushBlock {
    uint vertexID;      // VERTICES槽（FetchVertex*全家族首参，一枚开全通道）
    uint indexID;       // INDICES槽（索引流直读）
    uint primitiveInstanceID;      // B行号（模型矩阵/预留override）
    uint _padding;
} MESH_PUSH;

void main()
{
    uint materialID     = gl_InstanceIndex;                             // firstInstance=材质id（命令装载）
    uint index          = gl_VertexIndex;                                          // 索引化绘制：IA已解析顶点号（严禁二次索引）
    uint vertex         = MESH_PUSH.vertexID;

    mat4 model          = FetchModel(MESH_PUSH.primitiveInstanceID);
    mat4 prevModel      = FetchPrevModel(MESH_PUSH.primitiveInstanceID);
    vec4 pos            = FetchVertexPos(vertex, index);
    vec3 worldNormal    = FetchWorldNormal(FetchVertexNormal(vertex, index), model);
    vec4 worldTangent   = FetchWorldTangent(FetchVertexTangent(vertex, index), model);
    vec3 color          = FetchVertexColor(vertex, index);
    vec2 texCoord       = FetchVertexTexCoord(vertex, index);

    OUT_POSITION        = model * pos;
    OUT_PREV_POSITION   = prevModel * pos;
    VIS_OUT_COLOR       = color;
    OUT_TEXCOORD        = texCoord;
    OUT_NORMAL          = worldNormal;
    OUT_TANGENT         = worldTangent;
    OUT_ID              = materialID;
    OUT_PRIMITIVE_INSTANCE_ID       = MESH_PUSH.primitiveInstanceID;

    gl_Position = CAMERA.viewProj * model * pos;
}


