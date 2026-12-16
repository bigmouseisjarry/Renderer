#version 460
#extension GL_GOOGLE_include_directive : enable

#include "include/common.glsl"

layout(location = 0) in vec3 IN_POS;
layout(location = 0) out vec4 VIS_OUT_COLOR;

void main() 
{
    uint primitiveInstanceID               = gl_InstanceIndex;
    GizmoBoxInfo info           = GIZMO_DRAW_DATA.boxes[primitiveInstanceID];

    VIS_OUT_COLOR                   = info.color;

    vec4 pos = vec4(IN_POS * info.extent + info.center, 1.0f);
    gl_Position = CAMERA.viewProj * pos;
}


