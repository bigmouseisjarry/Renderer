#pragma once

#include "Component.h"
#include "Function/Render/RenderPass/MeshPass.h"
#include "Function/Render/RenderResource/Drawable.h"
#include "Function/Render/RenderResource/Material.h"
#include "Function/Render/RenderResource/Model.h"
#include "Function/Render/RenderResource/Shader.h"
#include "Function/Render/RenderResource/Texture.h"
#include <cstdint>

class SkyboxComponent : public Component, public Drawable
{
public:
	SkyboxComponent();
	~SkyboxComponent();

	virtual void OnInit() override;
	virtual void OnUpdate(float deltaTime) override;

    virtual std::string GetTypeName() override		{ return "Skybox Component"; }
	virtual ComponentType GetType() override	    { return SKYBOX_COMPONENT; }

    void SetIntencity(float intencity)              { this->intencity = intencity; };  
    void SetSkyboxTexture(TextureRef texture);     
    uint32_t GetMaterialID()                        { return material ? material->GetMaterialID() : 0; }  

	virtual void CollectDrawBatch(std::vector<MeshBatch>& batches) override;
	virtual void CollectPrimitiveCullEntry(std::vector<PrimitiveCullEntry>& cullList, uint32_t& primitiveInstanceCount) override;

private:
    ModelRef model;
    MaterialRef material;
    std::vector<MaterialRef> materials;         // 覆盖表单元素表（Section0=组件skybox材质；段级批收集期消费）

    TextureRef skyboxTexture;

    ShaderRef vertexShader;
    ShaderRef fragmentShader;

    uint32_t primitiveInstanceID = 0;      // B行号/实例号
    uint32_t primitiveID = 0;   // A行号（12-09 A/B双层刀）
    Mat4 prevTransform = Mat4::Identity();  // 刀1：上帧transform（A行prevBaseTransform源；天空盒跟相机逐帧滚动）

    float intencity = 1.0f;
};