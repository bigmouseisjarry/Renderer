#pragma once

#include "Core/Math/BoundingBox.h"
#include "Core/Math/Math.h"
#include "Function/Global/Definations.h"
#include "Core/Mesh/Mesh.h"
#include "Core/Mesh/VirtualMesh/NaniteHierarchy.h"
#include "Core/Mesh/VirtualMesh/NanitePage.h"
#include "Core/Mesh/VirtualMesh/VirtualMesh.h"
#include "Core/Util/IndexAlloctor.h"
#include "Function/Render/RenderResource/Buffer.h"
#include "Function/Render/RenderResource/Texture.h"
#include "Material.h"

#include <assimp/Importer.hpp>
#include <assimp/scene.h>
#include <assimp/postprocess.h>

#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

struct ModelProcessSetting
{
    bool smoothNormal = false;                  // 生成平滑法线
    bool flipUV = false;                        // 翻转UV
    bool loadMaterials = false;                 // 读取文件中的材质并生成材质资源
    bool tangentSpace = false;                  // 生成切线
    bool generateBVH = false;                   // 生成BVH
    bool generateNanite = false;                // 生成虚拟几何体（v2generateCluster/generateVirtualMesh二合一，
                                                // "只产出cluster"中间档死亡——摊平=万能前端，开启即完整多LOD管线）
    bool forcePngTexture = false;               // 强制纹理使用.png后缀（目前不支持部分纹理格式，自己手动处理生成png文件）
};

struct SubmeshData
{
    Mat4 transform = Mat4::Identity();                          // 模型载入时还有一个矩阵 从树的局部坐标变换到local坐标系，类似骨骼
    // 摊平烘焙变换后husk恒Identity、唯一读者（MRC localScale组装）随localScale字段同批退役

    std::shared_ptr<Mesh> mesh;                                 // CPU端的mesh（摊平拼接源/case A OBJECTS sphere与box）

    // sourceMaterialIndex（Flatten分组键=
    //   materials[i]指针直取，ID=下标即身份）/virtualMesh（husk化后恒null）/vertexBuffer与indexBuffer
    //  （per-submesh对随2a-step0退役，唯一引用=休眠surface cache死块已同步删）/meshClusterID（分配点随
    //   generateCluster退役，begin恒0死账）/blas
};

// 材质段（v2摊平）：模型合并IB上的一个三角形连续区间，同段同材质（UE FStaticMeshSection语义：索引区间，非物理拆分）
struct SectionData
{
    uint32_t firstIndex = 0;        // 模型合并IB内的起始索引（单位=索引，即 firstTriangle*3）
    uint32_t triangleCount = 0;     // 真实三角形数（case A无幽灵三角形）
    uint32_t materialID = 0;        // GPU材质池下标（Material::GetMaterialID()），命令firstInstance直接装载
    uint32_t firstSubmesh = 0;      // 本段代表submesh下标（组件按submesh给材质时的映射键）
};

class Model
{
public:
    Model(std::string path, ModelProcessSetting processSetting);
    ~Model();

    // inline std::string GetPath()                                { return path; }
    // inline ModelProcessSetting GetProcessSetting()              { return processSetting; }

    // void SetPath(std::string path)                              { this->path = path; }
    // void SetProcessSetting(ModelProcessSetting processSetting)  { this->processSetting = processSetting; }

    // ---- 摊平资产----
    inline uint32_t GetSectionCount()                           { return sections.size(); }
    inline bool IsNanite() const                                { return processSetting.generateNanite; }   // v2消费门判别（摊平分支 vs cluster分支）
    const SectionData& Section(uint32_t sectionIndex)           { return sections[sectionIndex]; }
    MaterialRef GetSectionMaterial(uint32_t sectionIndex)       { return sectionIndex < sectionMaterials.size() ? sectionMaterials[sectionIndex] : nullptr; }
    VertexBufferRef GetVertexBuffer()                           { return vertexBuffer; }   // per-Model合并buffer对
    IndexBufferRef GetIndexBuffer()                             { return indexBuffer; }
    RHIBottomLevelAccelerationStructureRef GetBLAS()            { return blas; }            // per-Model BLAS（每Section一geometry）
    RHIClusterAccelerationStructurePoolRef GetClasp() const     { return clasp; }           // 刀B：clasp（非nanite恒null）

    // ---- 刀C：cblas目的地盒（manager注册期填写，MRC只读——收集路径零manager调用，与case A分支同构）----
    RHIClusterBottomLevelStructureRef GetClusterBottomLevel(uint32_t slot) const    { return cblas[slot]; }
    uint32_t GetClusterWritebackRow() const                     { return clusterWritebackRow; }
    void DepositClusterBottomLevel(uint32_t slot, RHIClusterBottomLevelStructureRef cbls)   { cblas[slot] = cbls; }
    void DepositClusterWritebackRow(uint32_t row)               { clusterWritebackRow = row; }   // 注册期最后调用=TSO序提交标志
    const Mesh& FlattenedMesh()                                 { return *flattenedMesh; }  // 模型级bounds/通道数据（OBJECTS填表用；成员已MeshRef化=解引用）

    // ---- Nanite资产访问器（2d诊断/回查钥匙）----
    inline uint32_t GetNanitePageCount()                        { return (uint32_t)nanitePages.size(); }
    const NanitePage& GetNanitePage(uint32_t i)                 { return nanitePages[i]; }   // CLAS构建读页CPU体（地址行/段基址换算BDA偏移）
    std::shared_ptr<VirtualMesh> GetNaniteVirtualMesh()         { return naniteVirtualMesh; }       // 仅加载期非空（BuildNaniteFromSections尾释放），运行时恒nullptr

protected:
    bool LoadFromFile(std::string path);
    void ProcessNode(aiNode* node, const aiScene* scene, std::vector<aiMesh*>& processMeshes, aiMatrix4x4 mat);
    void ProcessMesh(aiMesh* mesh, const aiScene* scene, int index);
    Mat4 ProcessTransform(aiMatrix4x4 mat);
    void ExtractBoneWeights(Mesh* submesh, aiMesh* mesh, const aiScene* scene);
    std::shared_ptr<Texture> LoadMaterialTexture(aiMaterial* mat, aiTextureType type);
    void Flatten();                                             // 摊平：节点变换烘焙→按材质合并→焊接→mikktspace重算→bounds
    void BuildNaniteFromSections();                             // v2摊平产物按Section重建submesh+逐Section虚拟网格（万能前端的Nanite半边）
    void BuildCaseAGPUResources();                              // case A GPU资源（buffer对+BLAS）——LoadFromFile尾部调用
    void BuildClusterAccelerationStructurePool();               // 刀B RT资源化：clasp自建（页数据装配descs+u32索引物化+NV批量build一体构造）——BuildNaniteFromSections内原BuildNaniteCLAS调用点调用

    std::vector<SubmeshData> submeshes;
    std::vector<MaterialRef> materials;                         // 载入期per-submesh材质（Flatten分组键输入；Flatten尾clear——Section域权威=sectionMaterials/组件材质表）

    // ---- 摊平资产----
    std::vector<SectionData> sections;                          // Section表（材质段区间）
    std::vector<MaterialRef> sectionMaterials;                  // 每Section材质资产（管线状态用；与sections同下标）
    MeshRef flattenedMesh;                                      // CPU侧摊平结果（烘焙/焊接/切线重算后的最终形态；MeshRef化=Build直传省wholeMesh全量拷贝+weld中转dance退役）
    std::vector<uint32_t> flattenedTriangleSections;            // v2逐三角Section账本（焊接后与index对齐，index/3条；步2整模型直切的簇标签源）；generateNanite才建+Build后释放
    VertexBufferRef vertexBuffer;                               // per-Model合并buffer对
    IndexBufferRef indexBuffer;

    RHIBottomLevelAccelerationStructureRef blas;                // per-Model BLAS（每Section一geometry窗口，共享受buffer对）
    // ---- RT资源（刀B资源化）：nanite侧clasp自建资产（与case A的blas成员对位）----
    RHIClusterAccelerationStructurePoolRef clasp;               // 逐簇CLAS集合池（一次NV批量build产物；页CPU体释放前建）
    RHIClusterBottomLevelStructureRef cblas[FRAMES_IN_FLIGHT];  // 刀C目的地：薄顶盖（每帧IMPLICIT重建；槽语义归manager——
                                                                //   本类只持"每槽一份"的存档位）
    uint32_t clusterWritebackRow = 0xFFFFFFFF;                  // manager回写表行（=注册表下标；patch旁表键；0xFFFFFFFF=未注册）

    // ---- Nanite页资产----
    // 全模型簇粗→细线性序贪心装箱（混层住页）；GPU上传体在RenderNaniteManager（全局页号）
    std::shared_ptr<VirtualMesh> naniteVirtualMesh;             // v2整模型单类直切（UE原形——Section只作材质域不再是切割边界）
    struct NaniteClusterPageRef
    {
        uint32_t clusterIndex = 0;                  // naniteVirtualMesh->clusters下标（步2起模型级）
        NaniteClusterPageAssignment where = {};     // 页落位{pageIndex, clusterInPage}
    };
    std::vector<NanitePage> nanitePages;                        // CPU页体（上传后GPU为权威；全部读者在BuildNaniteFromSections内，尾部整表释放）
    std::vector<NaniteClusterPageRef> naniteClusterRefs;        // 模型全局簇→页落位（构建序=粗→细）
    NaniteHierarchyBuildResult naniteHierarchy;                 // 层级树（2c：nodes/attached/roots；GPU体在manager）

public:
    const NaniteClusterPageRef& GetNaniteClusterRef(uint32_t i) { return naniteClusterRefs[i]; }    // 2d诊断/回查钥匙
    uint32_t GetNaniteClusterRefCount()                        { return (uint32_t)naniteClusterRefs.size(); }

protected:

    std::string path;
    ModelProcessSetting processSetting;

    uint64_t totalIndex = 0;    // 统计信息
    uint64_t totalVertex = 0;
    uint32_t totalClusterCnt = 0;
    uint32_t totalClusterMaxMip = 0;

    std::unordered_map<std::string, TextureRef> textureMap; // 加载材质时，单物体可能有多个重复的纹理引用，做个cache避免重复加载

private:
    Model() = default;
};
using ModelRef = std::shared_ptr<Model> ;


