#pragma once

#include "Core/Math/Math.h"
#include "Function/Render/RHI/RHIStructs.h"
#include "Function/Render/RenderResource/RenderStructs.h"
#include "Function/Render/RenderResource/Shader.h"
#include "Function/Render/RenderResource/Texture.h"
#include <array>
#include <cstdint>
#include <memory>

// 渲染三桶（材质单值词汇——一个材质恒属一桶；位集只在组装期产生=MaterialRelevance）
enum EBlendMode
{
    BLEND_Opaque = 0,       // 桶1：不透明（GBuffer延迟主箱；材质默认）
    BLEND_Translucent,      // 桶2：透明（TRANSPARENT_PASS槽nullptr在册，现由ForwardPass兜底=背景/透明域）
    BLEND_Masked,           // 桶3：masked（树叶/头发；暂无绘制者，"GBuffer二桶归一"设计挂账在册）
};

// 相关性摘要（UE FMaterialRelevance同款：纯位+|=，全卡唯一函数；不由Material持有——
//   组装期GetRelevance()逐材质现算，收集期逐Section |= 成摆放级并集；测试=直读具名位）
struct MaterialRelevance
{
    union
    {
        struct
        {
            uint32_t bOpaque      : 1;   // 桶1：不透明（GBuffer延迟主箱）
            uint32_t bTranslucent : 1;   // 桶2：透明（ForwardPass兜底）
            uint32_t bMasked      : 1;   // 桶3：masked（暂无绘制者，二桶归一挂账）
            uint32_t bCastShadow  : 1;   // 阴影准入（RT instance mask bit1源）
            uint32_t bSky         : 1;   // 支线位：背景替换层（UE bIsSky直译；SkyPass专属，Depth/GBuffer排天）
            uint32_t unused       : 27;
        };
        uint32_t raw = 0;
    };

    MaterialRelevance& operator|=(const MaterialRelevance& o) { raw |= o.raw; return *this; }
};

// 约等于Unity 的 shaderlab文件的抽象，拆成了Material+索引各个shader文件
// 到底应该如何抽象材质类？不是不能参考，但是太复杂了
// 目前选择不提供完整的光栅管线状态设置，仅设置材质的参数信息和着色器信息，（以及对应的延迟/前向管线？）
// TODO 给材质提供Uniform buffer？也只需要bindless就可以实现
class Material
{
public:
    Material();
    Material(const Material& other) = default;  // 可以拷贝构造
    ~Material();

    uint32_t GetMaterialID()                                { return materialID; }

    // 材质参数
    void SetBaseColor(Vec4 baseColor)                       { this->baseColor = baseColor;  Update(); }
    void SetEmission(Vec4 emission)                         { this->emission = emission;    Update(); }
    void SetRoughness(float roughness)                      { this->roughness = roughness;  Update(); }
    void SetMetallic(float metallic)                        { this->metallic = metallic;    Update(); }
    void SetAlphaClip(float alphaClip)                      { this->alphaClip = alphaClip;  Update(); }
    void SetIOR(float ior)                                  { this->ior = ior;              Update(); }
    void SetIridescence(bool iridescence)                   { this->iridescence = iridescence;          Update(); }
    void SetIndex2(float index2)                            { this->index2 = index2;        Update(); }
    void SetDinc(float dinc)                                { this->dinc = dinc;            Update(); }
    void SetUseVertexColor(bool useVertexColor)             { this->useVertexColor = useVertexColor;    Update(); }
    void SetTextureOffset(Vec2 textureOffset)               { this->textureOffset = textureOffset;      Update(); }
    void SetTextureScale(Vec2 textureScale)                 { this->textureScale = textureScale;        Update(); }
    void SetInt(int32_t data, uint32_t index)               { ints[index] = data;           Update(); }
    void SetFloat(float data, uint32_t index)               { floats[index] = data;         Update(); }
    void SetColor(Vec4 data, uint32_t index)                { colors[index] = data;         Update(); }
    void SetDiffuse(TextureRef texture)                     { textureDiffuse = texture;     Update(); }
    void SetNormal(TextureRef texture)                      { textureNormal = texture;      Update(); }
    void SetARM(TextureRef texture)                         { textureArm = texture;         Update(); }
    void SetSpecular(TextureRef texture)                    { textureSpecular = texture;    Update(); }
    void SetTexture2D(TextureRef texture, uint32_t index)   { texture2D[index] = texture;   Update(); } 
    void SetTextureCube(TextureRef texture, uint32_t index) { textureCube[index] = texture; Update(); } 
    void SetTexture3D(TextureRef texture, uint32_t index)   { texture3D[index] = texture;   Update(); } 
    void SetVertexShader(ShaderRef shader)                  { vertexShader = shader; }
    void SetGeometryShader(ShaderRef shader)                { geometryShader = shader; }
    void SetFragmentShader(ShaderRef shader)                { fragmentShader = shader; }

    inline Vec4 GetBaseColor() const                        { return this->baseColor; }
    inline Vec4 GetEmission() const                         { return this->emission; }
    inline float GetRoughness() const                       { return this->roughness; }
    inline float GetMetallic() const                        { return this->metallic; }
    inline float GetAlphaClip() const                       { return this->alphaClip; }
    inline float GetIOR() const                             { return this->ior; }
    inline bool GetIridescence() const                      { return this->iridescence; }
    inline float GetIndex2() const                          { return this->index2; }
    inline float GetDinc() const                            { return this->dinc; }
    inline bool GetUseVertexColor() const                   { return this->useVertexColor; }
    inline Vec2 GetTextureOffset() const                    { return this->textureOffset; }
    inline Vec2 GetTextureScale() const                     { return this->textureScale; }
    inline int32_t GetInt(uint32_t index) const             { return ints[index]; }
    inline float GetFloat(uint32_t index) const             { return floats[index]; }
    inline Vec4 GetColor(uint32_t index) const              { return colors[index]; }
    inline ShaderRef GetVertexShader() const                { return vertexShader; }
    inline ShaderRef GetGeometryShader() const              { return geometryShader; }
    inline ShaderRef GetFragmentShader() const              { return fragmentShader; }

    // 渲染管线设置
    uint32_t RenderQueue()                                  { return renderQueue; }
    EBlendMode BlendMode()                                  { return blendMode; }
    RasterizerCullMode CullMode()                           { return cullMode; }
    RasterizerFillMode GetFillMode()                        { return fillMode; }
    bool CastShadow()                                       { return castShadow; }
    bool Sky()                                              { return sky; }

    // 组装期摘要现算（UE UMaterialInterface::GetMaterialRelevance同款：从自持字段填位）
    MaterialRelevance GetRelevance() const
    {
        MaterialRelevance r = {};
        r.bOpaque      = (blendMode == BLEND_Opaque);
        r.bTranslucent = (blendMode == BLEND_Translucent);
        r.bMasked      = (blendMode == BLEND_Masked);
        r.bCastShadow  = castShadow;
        r.bSky         = sky;
        return r;
    }

    void SetRenderQueue(uint32_t queue)                     { renderQueue = queue; }
    void SetBlendMode(EBlendMode mode)                      { blendMode = mode; }
    void SetCullMode(RasterizerCullMode cull)               { cullMode = cull; }
    void SetFillMode(RasterizerFillMode fill)               { fillMode = fill; }
    void SetCastShadow(bool shadow)                         { castShadow = shadow; }
    void SetSky(bool sky)                                   { this->sky = sky; }

protected:
    Vec4 baseColor = Vec4::Ones();
    Vec4 emission = Vec4::Zero();

    float roughness = 0.9f;
    float metallic = 0.0f;
    float alphaClip = 0.0f;
    bool useVertexColor = false;
    float ior = 1.0f;               // 折射率
    bool iridescence = false;       // 虹彩标志
    float index2 = 1.0f;            // 虹彩基底折射率η3
    float dinc = 0.0f;              // 虹彩膜厚标度（Range约0-6）
    Vec2 textureOffset = Vec2::Zero();
    Vec2 textureScale = Vec2::Ones();

    std::array<int32_t, 8> ints = { 0 };
    std::array<float, 8> floats = { 0.0f };
    std::array<Vec4, 8> colors = { Vec4::Zero() };

    TextureRef textureDiffuse;
    TextureRef textureNormal;
    TextureRef textureArm;
    TextureRef textureSpecular;

    std::array<TextureRef, 8> texture2D;
    std::array<TextureRef, 4> textureCube;
    std::array<TextureRef, 4> texture3D;

    // 着色器引用
    ShaderRef vertexShader;                                     // 材质使用的着色器，若为空则可能使用各个pass的默认着色器
    ShaderRef geometryShader;
    ShaderRef fragmentShader;

    void Update();

protected:
    // 渲染管线设置
    uint32_t renderQueue = 1000;                                // 用于指示渲染顺序
    EBlendMode blendMode = BLEND_Opaque;                        // 三桶归属（材质默认第一桶不透明）
                                                                // TODO 是否加入混合信息？

    RasterizerCullMode cullMode = CULL_MODE_BACK;               // 剔除模式
    RasterizerFillMode fillMode = FILL_MODE_SOLID;              // 填充模式
    bool castShadow = true;                                     // 是否加入阴影pass渲染
    bool sky = false;                                           // 是否天空/背景替换层（bSky支线位源）

    // GPU 数据
    MaterialInfo materialInfo;      // 提交给GPU的信息和下标ID
    uint32_t materialID;
};
using MaterialRef = std::shared_ptr<Material> ;



