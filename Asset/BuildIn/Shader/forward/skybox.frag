#version 460
#extension GL_GOOGLE_include_directive : enable

#include "include/common.glsl"

layout(location = 0) in vec3 IN_CUBE_SAMPLE_VECTOR;
layout(location = 1) in flat uint IN_ID;

// G-Buffer档案输出（12-08三桶化：skybox归Opaque桶进Depth/GBuffer——一版档案frag通吃两pass，
// depth-only管线无color RT=输出合法忽略）
layout(location = 0) out vec4 OUT_GBUFFER_DIFFUSE;                  // diffuse=0：压掉直射漫反射
layout(location = 1) out vec4 OUT_GBUFFER_NORMAL;                   // +z（UNLIT不消费）
layout(location = 2) out vec4 OUT_GBUFFER_EMISSION;                 // 天空色RGBM——DeferredLighting合成链唯一出笔
layout(location = 3) out vec4 OUT_GBUFFER_VELOCITY;                 // 天空无视差，填0（旋转拖影=效果调优项）
layout(location = 4) out uint OUT_GBUFFER_PRIMITIVE_INSTANCE_ID;
layout(location = 5) out vec4 OUT_GBUFFER_GEOMETRIC_NORMAL_AO;
layout(location = 6) out vec4 OUT_GBUFFER_SPECULAR_F0;              // F0=0：压掉镜面

void main()
{
    vec3 skyColor = FetchSkyLight(IN_CUBE_SAMPLE_VECTOR);

    OUT_GBUFFER_DIFFUSE              = vec4(0.0f, 0.0f, 0.0f, 0.0f);
    OUT_GBUFFER_NORMAL               = vec4(EncodeGBufferNormal(vec3(0.0f, 0.0f, 1.0f)), 0.0f);
    OUT_GBUFFER_EMISSION             = EncodeEmissionRGBM(skyColor);
    OUT_GBUFFER_VELOCITY             = vec4(0.0f);
    OUT_GBUFFER_PRIMITIVE_INSTANCE_ID            = IN_ID;
    OUT_GBUFFER_GEOMETRIC_NORMAL_AO  = vec4(EncodeGBufferNormal(vec3(0.0f, 0.0f, 1.0f)), 1.0f);
    OUT_GBUFFER_SPECULAR_F0          = vec4(0.0f);

    // 深度契约（12-08定案）：vert推z=0.9999w到far内侧防clip切割，skybox不写深度（材质depthWrite=false，
    // 深度图保持clear 1.0）——"depth==1.0=天空"精确判等族契约由clear值保证；gl_FragDepth方案已否决：
    //   它禁early-z，深度异常三角形全部放行落盘（大面积乱采样黑区）
}
