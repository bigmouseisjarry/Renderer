#version 460
#extension GL_GOOGLE_include_directive : enable

#include "include/common.glsl"

layout(location = 0) in vec2 IN_TEXCOORD;
layout(location = 1) in flat uint IN_ID;

void main()
{
    Material material = FetchMaterialByID(IN_ID);    // v2IN_ID=材质id（firstInstance载荷）
    vec4 albedo = FetchAlbedo(material, IN_TEXCOORD);
    if(material.alphaClip >= albedo.a)
        discard;    // 透明度测试
}