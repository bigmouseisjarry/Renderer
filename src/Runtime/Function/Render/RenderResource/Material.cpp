#include "Material.h"
#include "Core/Event/AllEvents.h"
#include "Function/Global/EngineContext.h"
#include "Function/Render/RenderResource/Shader.h"
#include "Function/Render/RenderResource/Texture.h"
#include <cstdint>
#include <memory>

Material::Material()
{
    materialID = EngineContext::RenderResource()->AllocateMaterialID();
    Update();
}

Material::~Material()
{
    if(!EngineContext::Destroyed() && materialID != 0) EngineContext::RenderResource()->ReleaseMaterialID(materialID);
}

void Material::Update()
{
    materialInfo = {};
    materialInfo.roughness = roughness;
    materialInfo.metallic = metallic;
    materialInfo.alphaClip = alphaClip;
    materialInfo.useVertexColor = useVertexColor ? 1 : 0;
    materialInfo.ior = ior;
    materialInfo.iridescence = iridescence ? 1 : 0;
    materialInfo.index2 = index2;
    materialInfo.dinc = dinc;

    materialInfo.baseColor = baseColor;
    materialInfo.emission = emission;

    if(textureDiffuse)  materialInfo.textureDiffuse = textureDiffuse->textureID;
    if(textureNormal)   materialInfo.textureNormal = textureNormal->textureID;
    if(textureArm)      materialInfo.textureArm = textureArm->textureID;
    if(textureSpecular) materialInfo.textureSpecular = textureSpecular->textureID;
    
    materialInfo.textureOffset = textureOffset;
    materialInfo.textureScale = textureScale;

    materialInfo.ints = ints;
    materialInfo.floats = floats;
    materialInfo.colors = colors;
    for(uint32_t i = 0; i < 8; i++) 
    {
        if(texture2D[i]) materialInfo.texture2D[i] = texture2D[i]->textureID;
    }
    for(uint32_t i = 0; i < 4; i++) 
    {
        if(textureCube[i]) materialInfo.textureCube[i] = textureCube[i]->textureID;
        if(texture3D[i]) materialInfo.texture3D[i] = texture3D[i]->textureID;
    }

    EngineContext::RenderResource()->SetMaterialInfo(materialInfo, materialID);
    EngineContext::Event()->AsyncDispatch(std::make_shared<MaterialUpdateEvent>(this, (uint64_t)this));
}

