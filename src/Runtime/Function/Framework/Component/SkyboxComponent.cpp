#include "SkyboxComponent.h"
#include "Core/Math/Math.h"
#include "Function/Framework/Component/TransformComponent.h"
#include "Function/Global/Definations.h"
#include "Function/Global/EngineContext.h"
#include "Function/Render/RHI/RHIStructs.h"
#include "Function/Render/RenderResource/Material.h"
#include "Function/Render/RenderResource/Model.h"
#include "Function/Render/RenderResource/Shader.h"
#include "Function/Render/RenderResource/Texture.h"
#include <memory>

SkyboxComponent::SkyboxComponent()
{
    const auto allocation = EngineContext::Render()->GetMeshManager()->AllocatePrimitive(1);   // A/B双层（12-09刀）：N=1退化形态
    primitiveID = allocation.primitiveID;
    primitiveInstanceID = allocation.primitiveInstanceBase;

    vertexShader = std::make_shared<Shader>(EngineContext::File()->ShaderPath() + "forward/skybox.vert.spv", SHADER_FREQUENCY_VERTEX);
    fragmentShader = std::make_shared<Shader>(EngineContext::File()->ShaderPath() + "forward/skybox.frag.spv", SHADER_FREQUENCY_FRAGMENT);

    material = std::make_shared<Material>();
    material->SetRenderQueue(10000);
    material->SetBlendMode(BLEND_Opaque);        // skybox=不透明背景（OP桶写深：顶点推z=w最远落笔=16处>0.99999f阈值契约值）
    material->SetCullMode(CULL_MODE_NONE);
    material->SetCastShadow(false);
    material->SetSky(true);                      // 刀2天空立户：bSky支线位→SkyPass专属（Depth/GBuffer排天）
    material->SetVertexShader(vertexShader);
    material->SetFragmentShader(fragmentShader);
    materials.push_back(material);              // 覆盖表单元素（Section0=组件skybox材质；material构造期定死不再换）

    ModelProcessSetting processSetting =  {
        .smoothNormal = false,
        .flipUV = false,
        .loadMaterials = false,
        .tangentSpace = true,
        .generateBVH = false,

        .generateNanite = false
    };
    model = std::make_shared<Model>("Asset/BuildIn/Model/Basic/cube.obj", processSetting);

    // 刀2循环1（注册期）：判决表构建（OnUpdate每帧抄票）
    EngineContext::Render()->GetMeshManager()->SetVerdicts(primitiveID, model.get(), &materials);
}

SkyboxComponent::~SkyboxComponent()
{
    if(!EngineContext::Destroyed() && primitiveInstanceID != 0)
    {
        EngineContext::Render()->GetMeshManager()->ReleasePrimitive({primitiveID, primitiveInstanceID}, 1);
    }
}

void SkyboxComponent::OnInit()
{
    Component::OnInit();

    if(skyboxTexture) material->SetTextureCube(skyboxTexture, 0);
}

void SkyboxComponent::OnUpdate(float deltaTime)
{
    InitComponentIfNeed();

    auto cameraComponent = EngineContext::World()->GetActiveScene()->GetActiveCamera();
    if(!cameraComponent) return;

    material->SetFloat(intencity, 0);

    Vec3 position = cameraComponent->GetPosition();
    Vec3 scale = Vec3(200, 200, 200);
    Quaternion rotation = Quaternion::Identity();

    Mat4 transform = Mat4::Identity();
    // 3X3的矩阵 从 (0,0)位置开始
    transform.block<3,3>(0,0) = rotation.toRotationMatrix() * scale.asDiagonal();
    transform.block<3,1>(0,3) = position;


    // A/B双层行（12-09刀）：天空盒=N=1退化形态，A行基准=B行世界=同一transform
    // 刀1：B行瘦身=model+componentIndex；A行+prevBase/钥匙1占位（天空盒跟相机=每帧重写prevBase=上帧transform）
    const auto& binRec = EngineContext::Render()->GetMeshManager()->GetVerdictRecord(primitiveID);
    PrimitiveRow componentRow = {};
    componentRow.baseTransform = transform;
    componentRow.prevBaseTransform = prevTransform;
    componentRow.instanceOffset = primitiveInstanceID;
    componentRow.numInstances = 1;
    componentRow.naniteResourceEntry = 0xFFFFFFFFu;
    componentRow.sphere = model->FlattenedMesh().sphere;
    componentRow.box = model->FlattenedMesh().box;
    componentRow.binTableOffset = binRec.binTableOffset;
    componentRow.meshPassMask   = binRec.meshPassMask;
    componentRow.sectionCount   = binRec.sectionCount;

    PrimitiveInstanceRow instanceRow = {};
    instanceRow.model = transform;
    instanceRow.primitiveIndex = primitiveID;

    EngineContext::Render()->GetMeshManager()->SetPrimitiveRow(componentRow, primitiveID);
    EngineContext::Render()->GetMeshManager()->SetPrimitiveInstanceRow(instanceRow, primitiveInstanceID);
    prevTransform = transform;
}

void SkyboxComponent::SetSkyboxTexture(TextureRef texture)       
{ 
    if(texture->GetTextureType() != TEXTURE_TYPE_CUBE)  
    {
        ENGINE_LOG_WARN("SkyboxComponent requires skybox texture type of cube!");
        return;
    }

    skyboxTexture = texture; 
    material->SetTextureCube(skyboxTexture, 0);
}

void SkyboxComponent::CollectPrimitiveCullEntry(std::vector<PrimitiveCullEntry>& cullList, uint32_t& primitiveInstanceCount)
{
    if(primitiveID == 0xFFFFFFFFu) return;          // 未注册=不参测
    cullList.push_back({primitiveID, 0x1u});        // 恒forceVisible（identity=sky域，绕视锥/遮挡测）
    primitiveInstanceCount += 1;                    // N=1（A行numInstances同源）
}

void SkyboxComponent::CollectDrawBatch(std::vector<MeshBatch>& batches)
{
    // skybox单段（12-13段级收集刀：批=A行×段0；组件skybox材质=覆盖表[0]解析终值）
    MaterialRef sectionMaterial = (materials.size() > 0 && materials[0]) ? materials[0] : nullptr;
    if(!sectionMaterial) return;
    const MaterialRelevance relevance = sectionMaterial->GetRelevance();
    if(!relevance.raw) return;

    MeshBatch batch = {};
    batch.primitiveInstanceID = primitiveInstanceID;
    batch.primitiveID = primitiveID;    // 刀2：循环2查判决块钥匙
    batch.sectionIndex = 0;
    batch.material = sectionMaterial;
    batch.relevance = relevance;
    batch.flattenModel = model;
    batches.push_back(batch);
}